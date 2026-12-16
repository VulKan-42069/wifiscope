#include "frames.h"

#include <algorithm>
#include <cstring>

namespace wifi {
namespace {

uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8)); }
uint32_t rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
uint64_t rd64(const uint8_t* p) {
    return static_cast<uint64_t>(rd32(p)) | (static_cast<uint64_t>(rd32(p + 4)) << 32);
}

size_t alignUp(size_t value, size_t align) { return (value + align - 1) & ~(align - 1); }

void copyMac(const uint8_t* p, Mac& mac) { std::copy(p, p + 6, mac.begin()); }

} // namespace

bool parseRadiotap(const uint8_t* data, size_t len, RadiotapInfo& out) {
    out = RadiotapInfo{};
    if (!data || len < 8) return false;
    if (data[0] != 0) return false; // radiotap version
    const uint16_t hdrLen = rd16(data + 2);
    if (hdrLen < 8 || hdrLen > len) return false;

    // The present bitmap may span multiple 32-bit words. Fields belonging to
    // the first word are laid out first, so only the first word is needed for
    // the low-numbered fields we care about.
    const uint32_t present = rd32(data + 4);
    size_t presentBytes = 4;
    while (presentBytes >= 4 && presentBytes < hdrLen) {
        const uint32_t word = rd32(data + 4 + presentBytes - 4);
        if ((word & 0x80000000u) == 0) break;
        presentBytes += 4;
    }
    size_t off = 4 + presentBytes;
    if (off > hdrLen) return false;

    // Alignment and size of radiotap fields 0..12.
    static const struct {
        uint8_t align;
        uint8_t size;
    } kFields[13] = {
        {8, 8}, // 0 TSFT
        {1, 1}, // 1 Flags
        {1, 1}, // 2 Rate
        {2, 4}, // 3 Channel
        {2, 2}, // 4 FHSS
        {1, 1}, // 5 dBm Antenna Signal
        {1, 1}, // 6 dBm Antenna Noise
        {2, 2}, // 7 Lock Quality
        {2, 2}, // 8 TX Attenuation
        {2, 2}, // 9 dB TX Attenuation
        {1, 1}, // 10 dBm TX Power
        {1, 1}, // 11 Antenna
        {2, 2}, // 12 dB Antenna Signal
    };

    for (int bit = 0; bit <= 12; ++bit) {
        if ((present & (1u << bit)) == 0) continue;
        off = alignUp(off, kFields[bit].align);
        if (off + kFields[bit].size > hdrLen) return false;
        const uint8_t* f = data + off;
        switch (bit) {
            case 1:
                out.hasFlags = true;
                out.flags = f[0];
                out.badFcs = (f[0] & 0x40) != 0;
                out.fcsAtEnd = (f[0] & 0x10) != 0;
                break;
            case 3: {
                const uint16_t freq = rd16(f);
                if (freq != 0) {
                    out.hasFreq = true;
                    out.freqMhz = freq;
                }
                break;
            }
            case 5:
                out.hasSignal = true;
                out.signalDbm = static_cast<int8_t>(f[0]);
                break;
            case 11:
                out.hasAntenna = true;
                out.antenna = f[0];
                break;
            case 12:
                if (!out.hasSignal) {
                    out.hasSignal = true;
                    out.signalDbm = static_cast<int16_t>(rd16(f));
                }
                break;
            default:
                break;
        }
        off += kFields[bit].size;
    }
    out.headerLength = hdrLen;
    return true;
}

bool parseDot11Header(const uint8_t* data, size_t len, Dot11FrameInfo& out) {
    out = Dot11FrameInfo{};
    if (!data || len < 10) return false;
    const uint16_t fc = rd16(data);
    if ((fc & 0x3) != 0) return false; // protocol version must be 0
    out.type = static_cast<uint8_t>((fc >> 2) & 0x3);
    out.subtype = static_cast<uint8_t>((fc >> 4) & 0xF);
    out.toDs = (fc & 0x0100) != 0;
    out.fromDs = (fc & 0x0200) != 0;
    out.retry = (fc & 0x0800) != 0;
    out.protectedFrame = (fc & 0x4000) != 0;
    out.order = (fc & 0x8000) != 0;
    copyMac(data + 4, out.addr1);
    if (out.type == 0 || out.type == 2) {
        if (len < 24) return false;
        copyMac(data + 10, out.addr2);
        copyMac(data + 16, out.addr3);
        if (out.type == 0) {
            out.headerLength = 24 + (out.order ? 4 : 0);
        } else {
            const bool qos = (out.subtype & 0x8) != 0;
            out.headerLength = 24 + (qos ? 2 : 0) + (out.order ? 4 : 0);
        }
    } else {
        out.headerLength = 10;
    }
    return true;
}

bool parseBeaconOrProbeResponse(const uint8_t* data, size_t len, const Dot11FrameInfo& hdr, BeaconBody& out) {
    out = BeaconBody{};
    if (!data || !(isBeaconFrame(hdr) || isProbeResponseFrame(hdr))) return false;
    const size_t off = hdr.headerLength != 0 ? hdr.headerLength : (24 + (hdr.order ? 4 : 0));
    if (len < off + 12) return false;
    const uint8_t* p = data + off;
    out.timestamp = rd64(p);
    out.beaconInterval = rd16(p + 8);
    out.capability = rd16(p + 10);
    out.ies = p + 12;
    out.iesLength = len - off - 12;
    return true;
}

bool parseProbeRequestIes(const uint8_t* data, size_t len, const Dot11FrameInfo& hdr, const uint8_t*& ies,
                          size_t& iesLength) {
    ies = nullptr;
    iesLength = 0;
    if (!data || !isProbeRequestFrame(hdr)) return false;
    const size_t off = hdr.headerLength != 0 ? hdr.headerLength : (24 + (hdr.order ? 4 : 0));
    if (len < off) return false;
    ies = data + off;
    iesLength = len - off;
    return true;
}

DataRole classifyDataFrame(const Dot11FrameInfo& hdr, Mac& bssid, Mac& client) {
    if (hdr.type != 2) return DataRole::None;
    if (!hdr.toDs && !hdr.fromDs) {
        bssid = hdr.addr3;
        client = hdr.addr2;
        return DataRole::Ibss;
    }
    if (hdr.toDs && !hdr.fromDs) {
        bssid = hdr.addr1;
        client = hdr.addr2;
        return DataRole::ToAp;
    }
    if (!hdr.toDs && hdr.fromDs) {
        bssid = hdr.addr2;
        client = hdr.addr1;
        return DataRole::FromAp;
    }
    bssid = hdr.addr1;
    client = hdr.addr2;
    return DataRole::Wds;
}

} // namespace wifi

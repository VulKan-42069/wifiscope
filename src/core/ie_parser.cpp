#include "ie_parser.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace wifi {
namespace {

uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8)); }
uint16_t rd16be(const uint8_t* p) { return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]); }
uint32_t rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
uint32_t rd32be(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

bool have(size_t n, size_t off, size_t len) { return off <= n && len <= n - off; }

void setErr(std::string& err, const std::string& msg) {
    if (err.empty()) err = msg;
}

std::string fmt(const char* format, ...) {
    char buf[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buf, sizeof(buf), format, args);
    va_end(args);
    return buf;
}

bool contains(const std::vector<uint32_t>& v, uint32_t value) {
    return std::find(v.begin(), v.end(), value) != v.end();
}

void addUnique(std::vector<double>& v, double value) {
    if (std::find(v.begin(), v.end(), value) == v.end()) v.push_back(value);
}

void normalizeRates(RateSet& rates) {
    auto norm = [](std::vector<double>& v) {
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
    };
    norm(rates.supported);
    norm(rates.basic);
}

// ---------------------------------------------------------------------------
// Security element parsers
// ---------------------------------------------------------------------------
bool parseKeyDescriptor(const uint8_t* p, size_t n, bool isWpa, SecurityInfo& sec, std::string& err) {
    size_t o = 0;
    if (!have(n, o, 2)) {
        setErr(err, "truncated key descriptor (version)");
        return false;
    }
    const uint16_t version = rd16(p + o);
    o += 2;
    if (!have(n, o, 4)) {
        setErr(err, "truncated key descriptor (group cipher)");
        return false;
    }
    const uint32_t group = rd32be(p + o);
    o += 4;
    if (!have(n, o, 2)) {
        setErr(err, "truncated key descriptor (pairwise count)");
        return false;
    }
    const uint16_t pairwiseCount = rd16(p + o);
    o += 2;
    if (pairwiseCount > (n - o) / 4) {
        setErr(err, "pairwise cipher list exceeds element length");
        return false;
    }
    std::vector<uint32_t> pairwise;
    pairwise.reserve(pairwiseCount);
    for (uint16_t i = 0; i < pairwiseCount; ++i) {
        pairwise.push_back(rd32be(p + o));
        o += 4;
    }
    if (!have(n, o, 2)) {
        setErr(err, "truncated key descriptor (AKM count)");
        return false;
    }
    const uint16_t akmCount = rd16(p + o);
    o += 2;
    if (akmCount > (n - o) / 4) {
        setErr(err, "AKM suite list exceeds element length");
        return false;
    }
    std::vector<uint32_t> akms;
    akms.reserve(akmCount);
    for (uint16_t i = 0; i < akmCount; ++i) {
        akms.push_back(rd32be(p + o));
        o += 4;
    }
    uint16_t caps = 0;
    uint32_t mgmt = 0;
    if (!isWpa) {
        if (have(n, o, 2)) {
            caps = rd16(p + o);
            o += 2;
        }
        // Optional PMKID Count (2) + PMKID List (16 * count) may precede the
        // optional Group Management Cipher Suite (4). Some APs (e.g. Ralink /
        // MediaTek) include a zero PMKID Count in beacons.
        const size_t remaining = n - o;
        if (remaining >= 6) {
            const uint16_t pmkidCount = rd16(p + o);
            const size_t mgmtOffset = 2 + static_cast<size_t>(pmkidCount) * 16;
            if (mgmtOffset + 4 <= remaining) {
                mgmt = rd32be(p + o + mgmtOffset);
            } else if (remaining >= 4) {
                mgmt = rd32be(p + o);
            }
        } else if (remaining >= 4) {
            mgmt = rd32be(p + o);
        }
    }
    if (isWpa) {
        sec.wpa = true;
        sec.wpaVersion = version;
        sec.wpaGroupCipher = group;
        sec.wpaPairwise = std::move(pairwise);
        sec.wpaAkms = std::move(akms);
    } else {
        sec.rsn = true;
        sec.groupCipher = group;
        sec.pairwiseCiphers = std::move(pairwise);
        sec.akms = std::move(akms);
        sec.rsnCapabilities = caps;
        sec.mgmtGroupCipher = mgmt;
    }
    return true;
}

void parseWpsTlv(const uint8_t* p, size_t n, SecurityInfo& sec) {
    sec.wps = true;
    size_t o = 0;
    while (have(n, o, 4)) {
        const uint16_t type = rd16be(p + o);
        const uint16_t len = rd16be(p + o + 2);
        o += 4;
        if (!have(n, o, len)) break;
        const uint8_t* v = p + o;
        switch (type) {
            case 0x1008:
                if (len >= 2) sec.wpsConfigMethods = rd16be(v);
                break;
            case 0x1011:
                sec.wpsDeviceName = sanitizeBytes(v, len);
                break;
            case 0x1021:
                sec.wpsManufacturer = sanitizeBytes(v, len);
                break;
            case 0x1023:
                sec.wpsModelName = sanitizeBytes(v, len);
                break;
            case 0x1024:
                sec.wpsModelNumber = sanitizeBytes(v, len);
                break;
            case 0x103C:
                if (len >= 1) sec.wpsRfBands = v[0];
                break;
            case 0x1041:
                if (len >= 1) sec.wpsSelectedRegistrar = v[0] != 0;
                break;
            case 0x1042:
                sec.wpsSerialNumber = sanitizeBytes(v, len);
                break;
            case 0x1044:
                if (len >= 1) {
                    if (v[0] == 1) sec.wpsState = "Not configured";
                    else if (v[0] == 2) sec.wpsState = "Configured";
                    else sec.wpsState = fmt("Unknown (%u)", static_cast<unsigned>(v[0]));
                }
                break;
            case 0x1047:
                if (len > 0) {
                    std::string uuid;
                    for (uint16_t i = 0; i < len; ++i) {
                        if (i == 4 || i == 6 || i == 8 || i == 10) uuid.push_back('-');
                        uuid += hexU8(v[i]);
                    }
                    sec.wpsUuidE = uuid;
                }
                break;
            case 0x104A:
                if (len >= 1) {
                    if (len >= 2 && v[0] <= 9 && v[1] <= 9) {
                        sec.wpsVersion = fmt("%u.%u", static_cast<unsigned>(v[0]), static_cast<unsigned>(v[1]));
                    } else {
                        sec.wpsVersion = fmt("%u.%u", static_cast<unsigned>(v[0] >> 4),
                                             static_cast<unsigned>(v[0] & 0x0F));
                    }
                }
                break;
            case 0x1053:
                if (len >= 2) sec.wpsSelectedConfigMethods = rd16be(v);
                break;
            case 0x1054:
                if (len >= 8) {
                    std::copy(v, v + 8, sec.wpsPrimaryDeviceType.begin());
                    sec.hasWpsPrimaryDeviceType = true;
                }
                break;
            case 0x1057:
                if (len >= 1) sec.wpsLocked = v[0] != 0;
                break;
            default:
                break;
        }
        o += len;
    }
}

// ---------------------------------------------------------------------------
// HT / VHT helpers
// ---------------------------------------------------------------------------
void htStreamInfo(const HtCapabilities& ht, int& streams, int& maxMcs) {
    streams = 0;
    maxMcs = 0;
    for (int s = 0; s < 4; ++s) {
        const uint8_t mask = ht.mcs[static_cast<size_t>(s)];
        if (mask == 0) continue;
        ++streams;
        for (int b = 7; b >= 0; --b) {
            if (mask & (1u << b)) {
                maxMcs = std::max(maxMcs, s * 8 + b);
                break;
            }
        }
    }
}

void vhtStreamInfo(uint16_t map, int& streams, int& maxMcs) {
    streams = 0;
    maxMcs = 0;
    for (int s = 0; s < 8; ++s) {
        const uint8_t v = static_cast<uint8_t>((map >> (2 * s)) & 0x3);
        if (v == 3) continue;
        ++streams;
        maxMcs = std::max(maxMcs, 7 + static_cast<int>(v));
    }
}


std::string joinList(const std::vector<std::string>& items, const char* sep = ", ") {
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i) out += sep;
        out += items[i];
    }
    return out;
}

// ---------------------------------------------------------------------------
// Element parser
// ---------------------------------------------------------------------------
void parseElementBody(const IeElement& el, DecodedIe& d, std::string& err) {
    const uint8_t* p = el.body.data();
    const size_t n = el.body.size();

    if (el.id == 0) { // SSID
        d.ssidSeen = true;
        d.ssid = el.body;
        d.ssidEmpty = isEmptySsid(el.body);
        if (n > 32) setErr(err, "SSID element longer than 32 octets");
        return;
    }
    if (el.id == 1 || el.id == 50) { // Supported / Extended Supported Rates
        for (size_t i = 0; i < n; ++i) {
            const bool basic = (p[i] & 0x80) != 0;
            const double mbps = static_cast<double>(p[i] & 0x7F) * 0.5;
            if (mbps <= 0.0) continue;
            addUnique(d.rates.supported, mbps);
            if (basic) addUnique(d.rates.basic, mbps);
        }
        return;
    }
    switch (el.id) {
        case 3: // DS Parameter Set
            if (n >= 1) {
                d.hasDsParam = true;
                d.dsChannel = p[0];
            }
            break;
        case 5: // TIM
            if (n >= 3) {
                d.tim.present = true;
                d.tim.dtimCount = p[0];
                d.tim.dtimPeriod = p[1];
                d.tim.bitmapControl = p[2];
            }
            break;
        case 7: { // Country
            if (n >= 3) {
                d.country.present = true;
                d.country.code = sanitizeBytes(p, 2);
                d.country.environment = static_cast<char>(p[2]);
                size_t o = 3;
                while (have(n, o, 3)) {
                    CountryChannel ch;
                    ch.firstChannel = p[o];
                    ch.channelCount = p[o + 1];
                    ch.maxPower = p[o + 2];
                    // A zero triplet is padding used by some APs.
                    if (ch.firstChannel == 0 && ch.channelCount == 0 && ch.maxPower == 0) break;
                    d.country.channels.push_back(ch);
                    o += 3;
                }
            }
            break;
        }
        case 11: // BSS Load (also used as QBSS Load)
            if (n >= 5) {
                d.load.present = true;
                d.load.stationCount = rd16(p);
                d.load.channelUtilization = p[2];
                d.load.availableCapacity = rd16(p + 3);
            }
            break;
        case 32: // Power Constraint
            if (n >= 1) {
                d.hasPowerConstraint = true;
                d.powerConstraint = p[0];
            }
            break;
        case 42: // ERP Information
            if (n >= 1) {
                d.erp.present = true;
                d.erp.value = p[0];
            }
            break;
        case 45: // HT Capabilities
            if (n >= 3) {
                d.ht.present = true;
                d.ht.info = rd16(p);
                d.ht.ampdu = p[2];
                if (n >= 19) std::copy(p + 3, p + 19, d.ht.mcs.begin());
                if (n >= 21) d.ht.extendedCaps = rd16(p + 19);
                if (n >= 25) d.ht.txBeamforming = rd32(p + 21);
                if (n >= 26) d.ht.antennaSelection = p[25];
            }
            break;
        case 48: // RSN
            parseKeyDescriptor(p, n, false, d.sec, err);
            break;
        case 54: // Mobility Domain
            if (n >= 3) {
                d.hasMobilityDomain = true;
                std::copy(p, p + 3, d.mobilityDomain.begin());
            }
            break;
        case 59: // Supported Operating Classes
            if (n >= 1) {
                d.hasSupportedOperatingClasses = true;
                d.supportedOperatingClasses = el.body;
            }
            break;
        case 61: // HT Operation
            if (n >= 3) {
                d.htOp.present = true;
                d.htOp.primaryChannel = p[0];
                d.htOp.info = rd16(p + 1);
            }
            break;
        case 70: // RM Enabled Capabilities
            if (n >= 1) {
                d.hasRmEnabledCaps = true;
                d.rmEnabledCaps = el.body;
            }
            break;
        case 107: // Interworking
            if (n >= 1) {
                d.interworking.present = true;
                d.interworking.accessNetworkType = p[0] & 0x0F;
                d.interworking.internet = (p[0] & 0x10) != 0;
                d.interworking.asra = (p[0] & 0x20) != 0;
                d.interworking.esr = (p[0] & 0x40) != 0;
                d.interworking.uesa = (p[0] & 0x80) != 0;
                if (n >= 3) {
                    d.interworking.hasVenue = true;
                    d.interworking.venueGroup = p[1];
                    d.interworking.venueType = p[2];
                }
                if (n >= 9) {
                    d.interworking.hasHessid = true;
                    std::copy(p + 3, p + 9, d.interworking.hessid.begin());
                }
            }
            break;
        case 111: // Roaming Consortium
            if (n >= 3) {
                d.hasRoamingConsortium = true;
                d.roamingConsortium = el.body;
            }
            break;
        case 127: // Extended Capabilities
            if (n >= 1) {
                d.hasExtendedCaps = true;
                d.extendedCaps = el.body;
            }
            break;
        case 191: // VHT Capabilities
            if (n >= 12) {
                d.vht.present = true;
                d.vht.info = rd32(p);
                d.vht.rxMcsMap = rd16(p + 4);
                d.vht.rxHighest = rd16(p + 6);
                d.vht.txMcsMap = rd16(p + 8);
                d.vht.txHighest = rd16(p + 10);
            }
            break;
        case 192: // VHT Operation
            if (n >= 5) {
                d.vhtOp.present = true;
                d.vhtOp.width = p[0];
                d.vhtOp.centerSeg0 = p[1];
                d.vhtOp.centerSeg1 = p[2];
                d.vhtOp.basicMcs = rd16(p + 3);
            }
            break;
        case 221: { // Vendor Specific
            if (n >= 4) {
                const uint32_t oui = (static_cast<uint32_t>(p[0]) << 16) |
                                     (static_cast<uint32_t>(p[1]) << 8) | p[2];
                const uint8_t type = p[3];
                if (oui == 0x0050F2 && type == 1) {
                    parseKeyDescriptor(p + 4, n - 4, true, d.sec, err);
                } else if (oui == 0x0050F2 && type == 2) {
                    d.sec.wmm = true;
                    if (n >= 6) {
                        d.sec.wmmInfo.present = true;
                        d.sec.wmmInfo.qosInfo = p[4];
                        d.sec.wmmInfo.reserved = p[5];
                    }
                } else if (oui == 0x0050F2 && type == 4) {
                    parseWpsTlv(p + 4, n - 4, d.sec);
                }
            }
            break;
        }
        case 244: // RSN Extension (RSNXE)
            if (n >= 1) {
                d.hasRsnx = true;
                d.rsnx = el.body;
            }
            break;
        case 255: { // Extension element
            switch (el.extId) {
                case 35: // HE Capabilities
                    if (n >= 17) {
                        d.he.present = true;
                        std::copy(p, p + 6, d.he.mac.begin());
                        std::copy(p + 6, p + 17, d.he.phy.begin());
                        if (n > 17) d.he.mcsNss.assign(p + 17, p + n);
                    }
                    break;
                case 36: // HE Operation
                    if (n >= 6) {
                        d.heOp.present = true;
                        std::copy(p, p + 3, d.heOp.raw.begin());
                        const uint32_t v = static_cast<uint32_t>(p[0]) |
                                           (static_cast<uint32_t>(p[1]) << 8) |
                                           (static_cast<uint32_t>(p[2]) << 16) |
                                           (static_cast<uint32_t>(p[3]) << 24);
                        d.heOp.defaultPeDuration = static_cast<uint8_t>(v & 0x7);
                        d.heOp.twtRequired = ((v >> 3) & 1u) != 0;
                        d.heOp.txopRtsThreshold = static_cast<uint16_t>((v >> 4) & 0x3FF);
                        d.heOp.vhtOpInfoPresent = ((v >> 14) & 1u) != 0;
                        d.heOp.coHostedBss = ((v >> 15) & 1u) != 0;
                        d.heOp.erSuDisabled = ((v >> 16) & 1u) != 0;
                        d.heOp.sixGhzOpInfoPresent = ((v >> 17) & 1u) != 0;
                        d.heOp.bssColor = static_cast<uint8_t>((v >> 24) & 0x3F);
                        d.heOp.partialBssColor = ((v >> 30) & 1u) != 0;
                        d.heOp.bssColorDisabled = ((v >> 31) & 1u) != 0;
                        d.heOp.basicMcsNss = rd16(p + 4);
                        size_t o = 6;
                        if (d.heOp.vhtOpInfoPresent) o += 3;
                        if (d.heOp.coHostedBss) o += 1;
                        if (d.heOp.sixGhzOpInfoPresent && have(n, o, 5)) {
                            d.he6gOp.present = true;
                            d.he6gOp.control = p[o];
                            d.he6gOp.ccfs0 = p[o + 1];
                            d.he6gOp.ccfs1 = p[o + 2];
                            d.he6gOp.minRate = rd16(p + o + 3);
                            d.he6gOp.channelWidthCode = static_cast<uint8_t>(p[o] & 0x03);
                            d.he6gOp.duplicateBeacon = (p[o] & 0x04) != 0;
                            d.he6gOp.regulatoryInfo = static_cast<uint8_t>((p[o] >> 3) & 0x07);
                        }
                    }
                    break;
                case 59: // HE 6 GHz Band Capabilities
                    if (n >= 2) {
                        d.he6gBandCap.present = true;
                        d.he6gBandCap.raw = rd16(p);
                    }
                    break;
                default:
                    break;
            }
            break;
        }
        default:
            break;
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Public parse entry points
// ---------------------------------------------------------------------------
void decodeIeBlob(const std::vector<uint8_t>& blob, DecodedIe& out, std::vector<IeElement>& elements,
                  std::string* error) {
    out = DecodedIe{};
    elements.clear();
    std::string err;
    size_t i = 0;
    while (i + 2 <= blob.size()) {
        const uint8_t id = blob[i];
        const uint8_t len = blob[i + 1];
        if (!have(blob.size(), i + 2, len)) {
            setErr(err, fmt("truncated IE id %u at offset %zu (length %u)", static_cast<unsigned>(id), i,
                            static_cast<unsigned>(len)));
            break;
        }
        IeElement el;
        el.id = id;
        el.offset = static_cast<uint32_t>(i);
        size_t bodyStart = i + 2;
        size_t bodyLen = len;
        if (id == 255) {
            if (len < 1) {
                setErr(err, fmt("extension IE without extension id at offset %zu", i));
                i += 2 + len;
                continue;
            }
            el.hasExt = true;
            el.extId = blob[bodyStart];
            ++bodyStart;
            --bodyLen;
        }
        el.body.assign(blob.begin() + static_cast<std::ptrdiff_t>(bodyStart),
                       blob.begin() + static_cast<std::ptrdiff_t>(bodyStart + bodyLen));
        parseElementBody(el, out, err);
        elements.push_back(std::move(el));
        i += 2 + len;
    }
    if (i < blob.size() && err.empty()) {
        setErr(err, fmt("trailing %zu byte(s) after last IE", blob.size() - i));
    }
    normalizeRates(out.rates);
    if (error) *error = err;
}

bool extractSsidFromIes(const uint8_t* data, size_t len, std::vector<uint8_t>& ssidOut, bool* found) {
    if (found) *found = false;
    if (!data) return false;
    size_t i = 0;
    while (i + 2 <= len) {
        const uint8_t id = data[i];
        const uint8_t l = data[i + 1];
        if (!have(len, i + 2, l)) return false;
        if (id == 0) {
            ssidOut.assign(data + i + 2, data + i + 2 + l);
            if (found) *found = true;
            return true;
        }
        i += 2 + l;
    }
    return false;
}

void deriveBssFields(BssEntry& bss) {
    DecodedIe& d = bss.dec;
    if ((bss.capability & 0x0010) != 0) d.sec.privacyBit = true;
    if (bss.securityEnabledOs) d.sec.privacyBit = true;

    if (isEmptySsid(bss.ssid) && d.ssidSeen && !isEmptySsid(d.ssid)) bss.ssid = d.ssid;
    bss.hiddenSsid = isEmptySsid(bss.ssid);

    if (bss.frequencyMhz != 0) {
        bss.band = bandFromFrequency(bss.frequencyMhz);
        bss.channel = channelFromFrequency(bss.frequencyMhz);
    }
    if (bss.channel == 0 && d.hasDsParam) bss.channel = d.dsChannel;

    int width = 0;
    bool w80p80 = false;
    uint32_t center = 0;
    uint32_t seg1 = 0;
    if (d.he6gOp.present) {
        static const int widths[4] = {20, 40, 80, 160};
        width = widths[d.he6gOp.channelWidthCode & 0x03];
        center = 5950u + 5u * d.he6gOp.ccfs0;
    } else if (d.vhtOp.present && d.vhtOp.width != 0) {
        const uint32_t f0 = 5000u + 5u * d.vhtOp.centerSeg0;
        const uint32_t f1 = 5000u + 5u * d.vhtOp.centerSeg1;
        if (d.vhtOp.width == 1) {
            width = 80;
            center = f0;
        } else if (d.vhtOp.width == 2) {
            width = 160;
            seg1 = f1;
            center = f1 ? (f0 + f1) / 2 : f0;
        } else if (d.vhtOp.width == 3) {
            width = 80;
            w80p80 = true;
            center = f0;
            seg1 = f1;
        }
    }
    if (width == 0) {
        if (d.htOp.present) {
            const int off = d.htOp.info & 0x03;
            const bool is40 = ((d.htOp.info & 0x0004) != 0) || off != 0;
            width = is40 ? 40 : 20;
            if (is40 && bss.frequencyMhz != 0) {
                if (off == 3) center = bss.frequencyMhz - 10;
                else if (off == 1) center = bss.frequencyMhz + 10;
                else center = bss.frequencyMhz;
            }
        } else if (d.ssidSeen || d.hasDsParam || !d.rates.supported.empty()) {
            // Legacy beacon/probe response without HT/VHT/HE operation elements.
            width = 20;
        }
    }
    if (center == 0 && bss.frequencyMhz != 0) center = bss.frequencyMhz;
    if (center == 0 && bss.channel != 0 && bss.band != 0) center = frequencyFromChannel(bss.band, bss.channel);
    bss.widthMhz = width;
    bss.width80p80 = w80p80;
    bss.centerFreqMhz = center;
    bss.centerFreqSeg1Mhz = seg1;

    std::string inferred;
    if (d.he.present || d.heOp.present || d.he6gOp.present || d.he6gBandCap.present) inferred = "802.11ax";
    else if (d.vht.present || d.vhtOp.present) inferred = "802.11ac";
    else if (d.ht.present || d.htOp.present) inferred = "802.11n";
    else if (d.erp.present) inferred = "802.11g";
    else if (!d.rates.supported.empty()) {
        if (bss.band == 2) inferred = "802.11b";
        else if (bss.band == 5) inferred = "802.11a";
        else inferred = "802.11";
    } else {
        inferred = "802.11";
    }
    if (!bss.phyFromOs) bss.phy = inferred;
    if (bss.phy.empty()) bss.phy = inferred;
}

// ---------------------------------------------------------------------------
// Names
// ---------------------------------------------------------------------------
std::string suiteOuiString(uint32_t suite) {
    return fmt("%02X:%02X:%02X:%u", (suite >> 24) & 0xFF, (suite >> 16) & 0xFF, (suite >> 8) & 0xFF,
               suite & 0xFF);
}

std::string cipherSuiteName(uint32_t suite) {
    switch (suite) {
        case 0x000FAC00: return "Use-Group";
        case 0x000FAC01: return "WEP-40";
        case 0x000FAC02: return "TKIP";
        case 0x000FAC04: return "CCMP-128";
        case 0x000FAC05: return "WEP-104";
        case 0x000FAC06: return "BIP-CMAC-128";
        case 0x000FAC08: return "GCMP-128";
        case 0x000FAC09: return "GCMP-256";
        case 0x000FAC0A: return "CCMP-256";
        case 0x000FAC0B: return "BIP-GMAC-128";
        case 0x000FAC0C: return "BIP-GMAC-256";
        case 0x000FAC0D: return "BIP-CMAC-256";
        case 0x0050F202: return "TKIP (WPA)";
        case 0x0050F204: return "CCMP-128 (WPA)";
        case 0x00147201: return "SMS4";
        default: return "Unknown (" + suiteOuiString(suite) + ")";
    }
}

std::string akmSuiteName(uint32_t suite) {
    switch (suite) {
        case 0x000FAC01: return "802.1X";
        case 0x000FAC02: return "PSK";
        case 0x000FAC03: return "FT-802.1X";
        case 0x000FAC04: return "FT-PSK";
        case 0x000FAC05: return "802.1X-SHA256";
        case 0x000FAC06: return "PSK-SHA256";
        case 0x000FAC07: return "TDLS";
        case 0x000FAC08: return "SAE";
        case 0x000FAC09: return "FT-SAE";
        case 0x000FAC0A: return "AP-PeerKey";
        case 0x000FAC0B: return "802.1X-Suite-B";
        case 0x000FAC0C: return "802.1X-Suite-B-192";
        case 0x000FAC0D: return "FT-802.1X-SHA384";
        case 0x000FAC0E: return "FILS-SHA256";
        case 0x000FAC0F: return "FILS-SHA384";
        case 0x000FAC10: return "FT-FILS-SHA256";
        case 0x000FAC11: return "FT-FILS-SHA384";
        case 0x000FAC12: return "OWE";
        case 0x000FAC13: return "FT-PSK-SHA384";
        case 0x000FAC14: return "PSK-SHA384";
        case 0x506F9A02: return "DPP";
        default: return "Unknown (" + suiteOuiString(suite) + ")";
    }
}

std::string wpsConfigMethodsString(uint16_t methods) {
    std::vector<std::string> out;
    if ((methods & 0x4008) == 0x4008) out.push_back("Physical Display");
    else if ((methods & 0x2008) == 0x2008) out.push_back("Virtual Display");
    else if (methods & 0x0008) out.push_back("Display");
    if ((methods & 0x0480) == 0x0480) out.push_back("Physical PushButton");
    else if ((methods & 0x0280) == 0x0280) out.push_back("Virtual PushButton");
    else if (methods & 0x0080) out.push_back("PushButton");
    if (methods & 0x0004) out.push_back("Label");
    if (methods & 0x0100) out.push_back("Keypad");
    if (methods & 0x0001) out.push_back("USBA");
    if (methods & 0x0002) out.push_back("Ethernet");
    if (methods & 0x0010) out.push_back("Ext NFC Token");
    if (methods & 0x0020) out.push_back("Int NFC Token");
    if (methods & 0x0040) out.push_back("NFC Interface");
    if (methods & 0x1000) out.push_back("P2PS");
    if (out.empty()) return "None";
    return joinList(out);
}

std::string capabilityFlags(uint16_t capability) {
    std::vector<std::string> f;
    if (capability & 0x0001) f.push_back("ESS");
    if (capability & 0x0002) f.push_back("IBSS");
    if (capability & 0x0004) f.push_back("CF-Pollable");
    if (capability & 0x0008) f.push_back("CF-Poll Request");
    if (capability & 0x0010) f.push_back("Privacy");
    if (capability & 0x0020) f.push_back("Short Preamble");
    if (capability & 0x0040) f.push_back("PBCC");
    if (capability & 0x0080) f.push_back("Channel Agility");
    if (capability & 0x0100) f.push_back("Spectrum Management");
    if (capability & 0x0200) f.push_back("QoS (WMM)");
    if (capability & 0x0400) f.push_back("Short Slot Time");
    if (capability & 0x0800) f.push_back("APSD");
    if (capability & 0x1000) f.push_back("Radio Measurement");
    if (capability & 0x2000) f.push_back("DSSS-OFDM");
    if (capability & 0x4000) f.push_back("Delayed Block Ack");
    if (capability & 0x8000) f.push_back("Immediate Block Ack");
    return f.empty() ? "None" : joinList(f);
}

// ---------------------------------------------------------------------------
// Security summaries
// ---------------------------------------------------------------------------
std::string securityClass(const SecurityInfo& s, bool privacyBit) {
    if (s.rsn) {
        const bool sae = contains(s.akms, 0x000FAC08) || contains(s.akms, 0x000FAC09);
        const bool owe = contains(s.akms, 0x000FAC12);
        const bool psk = contains(s.akms, 0x000FAC02) || contains(s.akms, 0x000FAC04) ||
                         contains(s.akms, 0x000FAC06) || contains(s.akms, 0x000FAC13) ||
                         contains(s.akms, 0x000FAC14);
        const bool ent = contains(s.akms, 0x000FAC01) || contains(s.akms, 0x000FAC03) ||
                         contains(s.akms, 0x000FAC05) || contains(s.akms, 0x000FAC0D) ||
                         contains(s.akms, 0x000FAC0E) || contains(s.akms, 0x000FAC0F) ||
                         contains(s.akms, 0x000FAC10) || contains(s.akms, 0x000FAC11);
        const bool suiteB192 = contains(s.akms, 0x000FAC0C);
        const bool suiteB = contains(s.akms, 0x000FAC0B) || suiteB192;
        const bool dpp = contains(s.akms, 0x506F9A02);
        if (suiteB192) return "WPA3-Enterprise 192-bit";
        if (suiteB) return "WPA3-Enterprise";
        if (sae && psk) return "WPA2/WPA3-Personal";
        if (sae) return "WPA3-Personal";
        if (owe && !ent && !psk && !sae) return "Enhanced Open (OWE)";
        if (ent && psk) return "WPA2-Enterprise/Personal";
        if (ent) return "WPA2-Enterprise";
        if (psk) return "WPA2-Personal";
        if (owe) return "Enhanced Open (OWE)";
        if (dpp) return "WPA3 (DPP)";
        return "RSN (other AKM)";
    }
    if (s.wpa) {
        const bool psk = contains(s.wpaAkms, 0x0050F202) || contains(s.wpaAkms, 0x0050F204) ||
                         contains(s.wpaAkms, 0x000FAC02) || contains(s.wpaAkms, 0x000FAC04);
        const bool ent = contains(s.wpaAkms, 0x0050F201) || contains(s.wpaAkms, 0x000FAC01) ||
                         contains(s.wpaAkms, 0x000FAC03);
        if (psk && !ent) return "WPA-Personal";
        if (ent && !psk) return "WPA-Enterprise";
        return "WPA (mixed)";
    }
    if (privacyBit) return "WEP / legacy privacy";
    return "Open";
}

std::string securitySummary(const SecurityInfo& s, bool privacyBit) {
    std::string out = securityClass(s, privacyBit);
    std::string cipher;
    if (s.rsn) {
        if (!s.pairwiseCiphers.empty()) {
            std::vector<std::string> names;
            for (uint32_t c : s.pairwiseCiphers) names.push_back(cipherSuiteName(c));
            cipher = joinList(names, "/");
        } else {
            cipher = cipherSuiteName(s.groupCipher);
        }
    } else if (s.wpa) {
        if (!s.wpaPairwise.empty()) {
            std::vector<std::string> names;
            for (uint32_t c : s.wpaPairwise) names.push_back(cipherSuiteName(c));
            cipher = joinList(names, "/");
        } else {
            cipher = cipherSuiteName(s.wpaGroupCipher);
        }
    }
    if (!cipher.empty()) out += " · " + cipher;
    if (s.rsn) {
        if (s.mfpr()) out += " · PMF required";
        else if (s.mfpc()) out += " · PMF capable";
    }
    if (s.wps) out += " · WPS";
    return out;
}

std::string wpsSummary(const SecurityInfo& s) {
    if (!s.wps) return "";
    std::vector<std::string> parts;
    if (!s.wpsVersion.empty()) parts.push_back("WPS " + s.wpsVersion);
    if (!s.wpsState.empty()) parts.push_back("state: " + s.wpsState);
    parts.push_back(s.wpsLocked ? "AP setup locked" : "AP setup unlocked");
    if (s.wpsSelectedRegistrar) parts.push_back("selected registrar");
    if (s.wpsConfigMethods) parts.push_back("methods: " + wpsConfigMethodsString(s.wpsConfigMethods));
    if (!s.wpsDeviceName.empty()) parts.push_back("device: \"" + s.wpsDeviceName + "\"");
    if (!s.wpsManufacturer.empty()) parts.push_back("vendor: \"" + s.wpsManufacturer + "\"");
    if (!s.wpsModelName.empty()) {
        std::string model = s.wpsModelName;
        if (!s.wpsModelNumber.empty()) model += " (" + s.wpsModelNumber + ")";
        parts.push_back("model: \"" + model + "\"");
    } else if (!s.wpsModelNumber.empty()) {
        parts.push_back("model #: \"" + s.wpsModelNumber + "\"");
    }
    if (!s.wpsSerialNumber.empty()) parts.push_back("serial: " + s.wpsSerialNumber);
    if (!s.wpsUuidE.empty()) parts.push_back("UUID-E: " + s.wpsUuidE);
    if (s.hasWpsPrimaryDeviceType) {
        const uint8_t* t = s.wpsPrimaryDeviceType.data();
        parts.push_back(fmt("device type: category %u, OUI %02X:%02X:%02X, subcategory %u",
                            rd16be(t), t[2], t[3], t[4], rd16be(t + 6)));
    }
    if (s.wpsRfBands) parts.push_back(fmt("RF bands 0x%02X", static_cast<unsigned>(s.wpsRfBands)));
    return joinList(parts, " · ");
}

std::string entrySecurityLabel(const BssEntry& bss) {
    const SecurityInfo& sec = bss.dec.sec;
    if (sec.rsn || sec.wpa) return securityClass(sec, sec.privacyBit);
    if (!bss.ieBlob.empty()) {
        return securityClass(sec, sec.privacyBit || (bss.capability & 0x0010) != 0 || bss.securityEnabledOs);
    }
    if (!bss.osAuth.empty() && bss.osAuth != "Open") {
        if (!bss.osCipher.empty() && bss.osCipher != "None") return bss.osAuth + " · " + bss.osCipher;
        return bss.osAuth;
    }
    const bool privacy = sec.privacyBit || (bss.capability & 0x0010) != 0 || bss.securityEnabledOs;
    return securityClass(sec, privacy);
}

// ---------------------------------------------------------------------------
// Capability summaries
// ---------------------------------------------------------------------------
std::string phyFullLabel(const BssEntry& bss) {
    const std::string& phy = bss.phy;
    if (phy.empty()) return "Unknown";
    if (phy.find('(') != std::string::npos) return phy;
    if (phy == "802.11ax") return bss.band == 6 ? "802.11ax (Wi-Fi 6E)" : "802.11ax (Wi-Fi 6)";
    if (phy == "802.11ac") return "802.11ac (Wi-Fi 5)";
    if (phy == "802.11n") return "802.11n (Wi-Fi 4)";
    if (phy == "802.11g") return "802.11g (Wi-Fi 3)";
    if (phy == "802.11a") return "802.11a (Wi-Fi 2)";
    if (phy == "802.11b") return "802.11b (Wi-Fi 1)";
    if (phy == "802.11be") return "802.11be (Wi-Fi 7)";
    if (phy == "802.11ad") return "802.11ad (WiGig)";
    return phy;
}

std::string widthLabel(const BssEntry& bss) {
    if (bss.widthMhz <= 0) return "?";
    if (bss.width80p80) return "80+80 MHz";
    return std::to_string(bss.widthMhz) + " MHz";
}

std::string htCapabilitySummary(const HtCapabilities& ht) {
    if (!ht.present) return "Not present";
    std::vector<std::string> parts;
    if (ht.info & 0x0001) parts.push_back("LDPC");
    if (ht.info & 0x0002) parts.push_back("20/40 MHz");
    const uint8_t smps = static_cast<uint8_t>((ht.info >> 2) & 0x3);
    if (smps == 1) parts.push_back("SM power save (static)");
    else if (smps == 2) parts.push_back("SM power save (dynamic)");
    if (ht.info & 0x0010) parts.push_back("Greenfield");
    if (ht.info & 0x0020) parts.push_back("SGI 20 MHz");
    if (ht.info & 0x0040) parts.push_back("SGI 40 MHz");
    if (ht.info & 0x0080) parts.push_back("TX STBC");
    const uint8_t rxStbc = static_cast<uint8_t>((ht.info >> 8) & 0x3);
    if (rxStbc) parts.push_back("RX STBC " + std::to_string(rxStbc));
    if (ht.info & 0x0400) parts.push_back("HT-delayed Block Ack");
    if (ht.info & 0x0800) parts.push_back("Max A-MSDU 7935");
    if (ht.info & 0x1000) parts.push_back("DSSS/CCK in 40 MHz");
    if (ht.info & 0x4000) parts.push_back("40 MHz intolerant");
    if (ht.info & 0x8000) parts.push_back("L-SIG TXOP protection");
    int streams = 0;
    int maxMcs = 0;
    htStreamInfo(ht, streams, maxMcs);
    if (streams > 0) {
        parts.push_back(fmt("%d RX stream%s, MCS 0-%d", streams, streams == 1 ? "" : "s", maxMcs));
    }
    parts.push_back(fmt("A-MPDU max exp %u", static_cast<unsigned>(ht.ampdu & 0x3)));
    return joinList(parts);
}

std::string htOperationSummary(const HtOperationInfo& op) {
    if (!op.present) return "Not present";
    const int off = op.info & 0x3;
    const char* sec = off == 1 ? "above" : off == 3 ? "below" : "none";
    const bool is40 = ((op.info & 0x0004) != 0) || off != 0;
    std::vector<std::string> parts;
    parts.push_back(fmt("primary channel %u", static_cast<unsigned>(op.primaryChannel)));
    parts.push_back(std::string("secondary channel ") + sec);
    parts.push_back(is40 ? "channel width 40 MHz" : "channel width 20 MHz");
    if (op.info & 0x0008) parts.push_back("RIFS");
    const uint8_t prot = static_cast<uint8_t>((op.info >> 4) & 0x3);
    if (prot) parts.push_back(prot == 1 ? "non-HT mixed mode" : prot == 3 ? "non-HT mixed + RIFS" : "RIFS protection");
    if (op.info & 0x0040) parts.push_back("non-HT OBSS present");
    if (op.info & 0x0080) parts.push_back("non-Greenfield HT stations present");
    return joinList(parts);
}

std::string vhtCapabilitySummary(const VhtCapabilities& vht) {
    if (!vht.present) return "Not present";
    std::vector<std::string> parts;
    const uint32_t i = vht.info;
    const uint32_t maxMpdu = i & 0x3;
    if (maxMpdu == 0) parts.push_back("max MPDU 3895");
    else if (maxMpdu == 1) parts.push_back("max MPDU 7991");
    else if (maxMpdu == 2) parts.push_back("max MPDU 11454");
    if (i & (1u << 2)) parts.push_back("160 MHz");
    if (i & (1u << 3)) parts.push_back("80+80 MHz");
    if (i & (1u << 4)) parts.push_back("RX LDPC");
    if (i & (1u << 5)) parts.push_back("SGI 80 MHz");
    if (i & (1u << 6)) parts.push_back("SGI 160 MHz");
    if (i & (1u << 7)) parts.push_back("TX STBC");
    const uint8_t rxStbc = static_cast<uint8_t>((i >> 8) & 0x7);
    if (rxStbc) parts.push_back("RX STBC " + std::to_string(rxStbc));
    if (i & (1u << 11)) parts.push_back("SU beamformer");
    if (i & (1u << 12)) parts.push_back("SU beamformee");
    if (i & (1u << 19)) parts.push_back("MU beamformer");
    if (i & (1u << 20)) parts.push_back("MU beamformee");
    if ((i & (1u << 11)) || (i & (1u << 12))) {
        parts.push_back(fmt("%u sounding dimension%s", static_cast<unsigned>(((i >> 13) & 0x7) + 1),
                            (((i >> 13) & 0x7) + 1) == 1 ? "" : "s"));
    }
    int rxStreams = 0, rxMax = 0, txStreams = 0, txMax = 0;
    vhtStreamInfo(vht.rxMcsMap, rxStreams, rxMax);
    vhtStreamInfo(vht.txMcsMap, txStreams, txMax);
    if (rxStreams) parts.push_back(fmt("RX %d stream%s MCS 0-%d", rxStreams, rxStreams == 1 ? "" : "s", rxMax));
    if (txStreams) parts.push_back(fmt("TX %d stream%s MCS 0-%d", txStreams, txStreams == 1 ? "" : "s", txMax));
    return joinList(parts);
}

std::string vhtOperationSummary(const VhtOperationInfo& op) {
    if (!op.present) return "Not present";
    if (op.width == 0) {
        return "channel width 20/40 MHz (HT format; channel width and center come from HT Operation) · basic MCS map 0x" +
               hexU8(static_cast<uint8_t>(op.basicMcs >> 8)) + hexU8(static_cast<uint8_t>(op.basicMcs & 0xFF));
    }
    std::vector<std::string> parts;
    const char* width = op.width == 1 ? "80 MHz" : op.width == 2 ? "160 MHz" : op.width == 3 ? "80+80 MHz" : "reserved";
    parts.push_back(std::string("channel width ") + width);
    parts.push_back(fmt("segment 0 center %u MHz", 5000u + 5u * op.centerSeg0));
    if (op.centerSeg1 && (op.width == 2 || op.width == 3)) {
        parts.push_back(fmt("segment 1 center %u MHz", 5000u + 5u * op.centerSeg1));
    }
    parts.push_back(fmt("basic MCS map 0x%04X", op.basicMcs));
    return joinList(parts);
}

std::string heCapabilitySummary(const HeCapabilities& he) {
    if (!he.present) return "Not present";
    std::string mac, phy;
    for (uint8_t b : he.mac) mac += hexU8(b);
    for (uint8_t b : he.phy) phy += hexU8(b);
    std::string out = "HE MAC capabilities 0x" + mac + " · HE PHY capabilities 0x" + phy;
    if (!he.mcsNss.empty()) out += " · HE-MCS/NSS " + hexBytes(he.mcsNss, 8);
    return out;
}

std::string heOperationSummary(const HeOperationInfo& op, const He6GhzOperationInfo& op6) {
    if (!op.present) return "Not present";
    std::vector<std::string> parts;
    parts.push_back(fmt("default PE %u", static_cast<unsigned>(op.defaultPeDuration)));
    parts.push_back(op.twtRequired ? "TWT required" : "TWT not required");
    parts.push_back(fmt("TXOP RTS threshold %u", op.txopRtsThreshold));
    parts.push_back(std::string("BSS color ") + std::to_string(op.bssColor) +
                    (op.bssColorDisabled ? " (disabled)" : op.partialBssColor ? " (partial)" : ""));
    parts.push_back(fmt("basic HE-MCS/NSS 0x%04X", op.basicMcsNss));
    if (op.vhtOpInfoPresent) parts.push_back("VHT operation info present");
    if (op.coHostedBss) parts.push_back("co-hosted BSS");
    if (op.erSuDisabled) parts.push_back("ER SU disabled");
    std::string out = joinList(parts);
    if (op6.present) {
        static const char* widths[4] = {"20 MHz", "40 MHz", "80 MHz", "160 MHz"};
        out += fmt(" · 6 GHz operation: width %s, CCFS0 %u, CCFS1 %u, min rate %u",
                   widths[op6.channelWidthCode & 0x3], static_cast<unsigned>(op6.ccfs0),
                   static_cast<unsigned>(op6.ccfs1), static_cast<unsigned>(op6.minRate));
        if (op6.duplicateBeacon) out += ", duplicate beacon";
    }
    return out;
}

OsRateSetView interpretOsRateSet(const std::vector<uint16_t>& raw) {
    OsRateSetView view;
    if (raw.empty()) return view;
    auto isLegacyRate = [](double r) {
        static const double kRates[] = {1.0, 2.0, 5.5, 6.0, 9.0, 11.0, 12.0, 18.0, 24.0, 36.0, 48.0, 54.0};
        for (double k : kRates) {
            if (std::fabs(r - k) < 1e-9) return true;
        }
        return false;
    };
    bool any8000 = false;
    bool any4000 = false;
    bool docsValid = true;
    bool altValid = true;
    for (uint16_t v : raw) {
        if (v & 0x8000) any8000 = true;
        if (v & 0x4000) any4000 = true;
        if (!isLegacyRate((v & 0x7FFF) * 0.5)) docsValid = false;
        if (!isLegacyRate(static_cast<double>(v & 0x3FFF))) altValid = false;
    }
    bool alt = false;
    if (docsValid && !altValid) alt = false;
    else if (altValid && !docsValid) alt = true;
    else if (any8000) alt = false;
    else if (any4000) alt = true;
    view.alternateConvention = alt;
    for (uint16_t v : raw) {
        double rate;
        bool basic;
        if (alt) {
            rate = static_cast<double>(v & 0x3FFF);
            basic = (v & 0x4000) != 0;
        } else {
            rate = static_cast<double>(v & 0x7FFF) * 0.5;
            basic = (v & 0x8000) != 0;
        }
        if (rate <= 0.0) continue;
        addUnique(view.supported, rate);
        if (basic) addUnique(view.basic, rate);
    }
    std::sort(view.supported.begin(), view.supported.end());
    std::sort(view.basic.begin(), view.basic.end());
    return view;
}

std::string countrySummary(const CountryInfo& country) {
    if (!country.present) return "not advertised";
    std::string out = country.code + ", ";
    const char env = country.environment;
    out += env == 'I' ? "indoor" : env == 'O' ? "outdoor" : env == ' ' ? "indoor/outdoor" : std::string(1, env);
    for (const CountryChannel& c : country.channels) {
        out += " · ";
        if (c.channelCount <= 1) {
            out += std::to_string(c.firstChannel);
        } else if (c.firstChannel >= 1 && c.firstChannel + c.channelCount - 1 <= 14) {
            out += std::to_string(c.firstChannel) + "-" + std::to_string(c.firstChannel + c.channelCount - 1);
        } else {
            out += "start " + std::to_string(c.firstChannel) + ", " + std::to_string(c.channelCount) + " channels";
        }
        out += " @ " + std::to_string(static_cast<unsigned>(c.maxPower)) + " dBm";
    }
    return out;
}

// ---------------------------------------------------------------------------
// IE names / per-element summaries
// ---------------------------------------------------------------------------
std::string ieName(const IeElement& ie) {
    if (ie.id == 255) {
        switch (ie.extId) {
            case 35: return "Extension: HE Capabilities";
            case 36: return "Extension: HE Operation";
            case 59: return "Extension: HE 6 GHz Band Capabilities";
            case 106: return "Extension: EHT Operation";
            case 107: return "Extension: EHT Multi-Link";
            case 108: return "Extension: EHT Capabilities";
            default: return "Extension (id " + std::to_string(ie.extId) + ")";
        }
    }
    switch (ie.id) {
        case 0: return "SSID";
        case 1: return "Supported Rates";
        case 2: return "FH Parameter Set";
        case 3: return "DS Parameter Set";
        case 4: return "CF Parameter Set";
        case 5: return "TIM";
        case 6: return "IBSS Parameter Set";
        case 7: return "Country";
        case 10: return "Request";
        case 11: return "BSS Load";
        case 12: return "EDCA Parameter Set";
        case 13: return "TSPEC";
        case 14: return "TCLAS";
        case 15: return "Schedule";
        case 16: return "Challenge Text";
        case 32: return "Power Constraint";
        case 33: return "Power Capability";
        case 34: return "TPC Request";
        case 35: return "TPC Report";
        case 36: return "Supported Channels";
        case 37: return "Channel Switch Announcement";
        case 38: return "Measurement Request";
        case 39: return "Measurement Report";
        case 40: return "Quiet";
        case 41: return "IBSS DFS";
        case 42: return "ERP Information";
        case 43: return "TS Delay";
        case 44: return "TCLAS Processing";
        case 45: return "HT Capabilities";
        case 46: return "QoS Capability";
        case 48: return "RSN";
        case 49: return "802.15.4 Coexistence";
        case 50: return "Extended Supported Rates";
        case 51: return "AP Channel Report";
        case 52: return "Neighbor Report";
        case 53: return "RCPI";
        case 54: return "Mobility Domain";
        case 55: return "Fast BSS Transition";
        case 56: return "Timeout Interval";
        case 57: return "RIC Data";
        case 58: return "DSE Registered Location";
        case 59: return "Supported Operating Classes";
        case 60: return "Extended Channel Switch Announcement";
        case 61: return "HT Operation";
        case 62: return "Secondary Channel Offset";
        case 63: return "BSS Average Access Delay";
        case 64: return "Antenna";
        case 65: return "RSNI";
        case 66: return "Measurement Pilot Transmission";
        case 67: return "BSS Available Admission Capacity";
        case 68: return "BSS AC Access Delay";
        case 69: return "Time Advertisement";
        case 70: return "RM Enabled Capabilities";
        case 71: return "Multiple BSSID";
        case 72: return "20/40 BSS Coexistence";
        case 74: return "Overlapping BSS Scan Parameters";
        case 76: return "MMIE";
        case 84: return "SSID List";
        case 107: return "Interworking";
        case 108: return "Advertisement Protocol";
        case 109: return "Expedited Bandwidth Request";
        case 110: return "QoS Map Set";
        case 111: return "Roaming Consortium";
        case 112: return "Emergency Alert";
        case 113: return "Mesh Configuration";
        case 114: return "Mesh ID";
        case 127: return "Extended Capabilities";
        case 191: return "VHT Capabilities";
        case 192: return "VHT Operation";
        case 221: return "Vendor Specific";
        case 244: return "RSN Extension (RSNXE)";
        default: return "Element " + std::to_string(ie.id);
    }
}

std::string ieSummary(const IeElement& ie) {
    DecodedIe tmp;
    std::string ignored;
    parseElementBody(ie, tmp, ignored);
    const uint8_t* p = ie.body.data();
    const size_t n = ie.body.size();

    switch (ie.id) {
        case 0:
            return formatSsid(ie.body);
        case 1:
        case 50: {
            std::vector<std::string> rates;
            for (double r : tmp.rates.supported) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%g%s", r,
                              std::find(tmp.rates.basic.begin(), tmp.rates.basic.end(), r) !=
                                      tmp.rates.basic.end() ? "*" : "");
                rates.push_back(buf);
            }
            return rates.empty() ? "(none)" : joinList(rates) + " Mbps (* = basic)";
        }
        case 3:
            return tmp.hasDsParam ? "Channel " + std::to_string(tmp.dsChannel) : "(short element)";
        case 5:
            return tmp.tim.present ? fmt("DTIM period %u, count %u, bitmap 0x%02X", tmp.tim.dtimPeriod,
                                         tmp.tim.dtimCount, tmp.tim.bitmapControl)
                                   : "(short element)";
        case 7:
            return tmp.country.present ? countrySummary(tmp.country) : "(short element)";
        case 11:
            return tmp.load.present
                       ? fmt("stations %u, utilization %u/255 (~%u%%), available capacity %u",
                             tmp.load.stationCount, tmp.load.channelUtilization,
                             (static_cast<unsigned>(tmp.load.channelUtilization) * 100u + 127u) / 255u,
                             tmp.load.availableCapacity)
                       : "(short element)";
        case 32:
            return tmp.hasPowerConstraint ? fmt("%u dB constraint", tmp.powerConstraint) : "(short)";
        case 42: {
            if (!tmp.erp.present) return "(short)";
            std::vector<std::string> flags;
            if (tmp.erp.value & 0x01) flags.push_back("non-ERP present");
            if (tmp.erp.value & 0x02) flags.push_back("use protection");
            if (tmp.erp.value & 0x04) flags.push_back("Barker preamble");
            return flags.empty() ? "no flags" : joinList(flags);
        }
        case 45:
            return htCapabilitySummary(tmp.ht);
        case 48:
            return securitySummary(tmp.sec, true);
        case 54:
            return tmp.hasMobilityDomain
                       ? fmt("MDID %02X:%02X:%02X", tmp.mobilityDomain[0], tmp.mobilityDomain[1],
                             tmp.mobilityDomain[2])
                       : "(short)";
        case 59:
            return fmt("%zu byte(s): %s", tmp.supportedOperatingClasses.size(),
                       hexBytes(tmp.supportedOperatingClasses, 16).c_str());
        case 61:
            return htOperationSummary(tmp.htOp);
        case 70:
            return fmt("%zu byte(s): %s", tmp.rmEnabledCaps.size(), hexBytes(tmp.rmEnabledCaps, 16).c_str());
        case 107: {
            if (!tmp.interworking.present) return "(short)";
            static const char* netTypes[] = {"Private", "Private with guest", "Chargeable public", "Free public",
                                             "Personal device", "Emergency services", "Reserved", "Test"};
            std::string out = "network: ";
            out += tmp.interworking.accessNetworkType < 8 ? netTypes[tmp.interworking.accessNetworkType]
                                                          : "Reserved";
            if (tmp.interworking.internet) out += ", Internet";
            if (tmp.interworking.asra) out += ", ASRA";
            if (tmp.interworking.esr) out += ", ESR";
            if (tmp.interworking.uesa) out += ", UESA";
            if (tmp.interworking.hasVenue)
                out += fmt(", venue group %u type %u", static_cast<unsigned>(tmp.interworking.venueGroup),
                           static_cast<unsigned>(tmp.interworking.venueType));
            if (tmp.interworking.hasHessid) out += ", HESSID " + macToString(tmp.interworking.hessid);
            return out;
        }
        case 111:
            return fmt("%zu byte(s): %s", tmp.roamingConsortium.size(), hexBytes(tmp.roamingConsortium, 16).c_str());
        case 127:
            return fmt("%zu byte(s): %s", tmp.extendedCaps.size(), hexBytes(tmp.extendedCaps, 16).c_str());
        case 191:
            return vhtCapabilitySummary(tmp.vht);
        case 192:
            return vhtOperationSummary(tmp.vhtOp);
        case 221: {
            if (n < 4) return hexBytes(ie.body, 24);
            const uint32_t oui = (static_cast<uint32_t>(p[0]) << 16) | (static_cast<uint32_t>(p[1]) << 8) | p[2];
            const uint8_t type = p[3];
            if (oui == 0x0050F2 && type == 1) return "WPA: " + securitySummary(tmp.sec, false);
            if (oui == 0x0050F2 && type == 2) {
                if (tmp.sec.wmmInfo.present)
                    return fmt("WMM parameter element, QoS info 0x%02X, reserved 0x%02X",
                               tmp.sec.wmmInfo.qosInfo, tmp.sec.wmmInfo.reserved);
                return "WMM element";
            }
            if (oui == 0x0050F2 && type == 4) return wpsSummary(tmp.sec);
            return fmt("OUI %02X:%02X:%02X, type %u, %s", p[0], p[1], p[2], static_cast<unsigned>(type),
                       hexBytes(p + 4, n - 4, 24).c_str());
        }
        case 244:
            return fmt("%zu byte(s): %s", tmp.rsnx.size(), hexBytes(tmp.rsnx, 16).c_str());
        case 255:
            switch (ie.extId) {
                case 35: return heCapabilitySummary(tmp.he);
                case 36: return heOperationSummary(tmp.heOp, tmp.he6gOp);
                case 59: return tmp.he6gBandCap.present ? fmt("0x%04X", tmp.he6gBandCap.raw) : "(short)";
                case 106: return "EHT Operation (" + std::to_string(n) + " bytes, not decoded)";
                case 107: return "EHT Multi-Link (" + std::to_string(n) + " bytes, not decoded)";
                case 108: return "EHT Capabilities (" + std::to_string(n) + " bytes, not decoded)";
                default: return fmt("%zu byte(s): %s", n, hexBytes(ie.body, 24).c_str());
            }
        default:
            return hexBytes(ie.body, n > 32 ? 32 : n);
    }
}

} // namespace wifi

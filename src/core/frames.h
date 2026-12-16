#pragma once

#include <cstddef>
#include <cstdint>

#include "util.h"

namespace wifi {

struct RadiotapInfo {
    size_t headerLength = 0;
    bool hasFreq = false;
    uint32_t freqMhz = 0;
    bool hasSignal = false;
    int signalDbm = 0;
    bool hasFlags = false;
    uint8_t flags = 0;
    bool badFcs = false;
    bool fcsAtEnd = false;
    bool hasAntenna = false;
    uint8_t antenna = 0;
};

// Parse a radiotap header. Supports the fields needed for passive scanning
// (TSFT, flags, rate, channel, dBm antenna signal/noise, antenna, dB antenna
// signal). Returns false when the header is malformed or truncated.
bool parseRadiotap(const uint8_t* data, size_t len, RadiotapInfo& out);

struct Dot11FrameInfo {
    uint8_t type = 0;
    uint8_t subtype = 0;
    bool toDs = false;
    bool fromDs = false;
    bool order = false;
    bool retry = false;
    bool protectedFrame = false;
    Mac addr1{};
    Mac addr2{};
    Mac addr3{};
    size_t headerLength = 0;
};

// Parse the IEEE 802.11 MAC header. Only version 0 frames are accepted.
bool parseDot11Header(const uint8_t* data, size_t len, Dot11FrameInfo& out);

inline bool isBeaconFrame(const Dot11FrameInfo& f) { return f.type == 0 && f.subtype == 8; }
inline bool isProbeRequestFrame(const Dot11FrameInfo& f) { return f.type == 0 && f.subtype == 4; }
inline bool isProbeResponseFrame(const Dot11FrameInfo& f) { return f.type == 0 && f.subtype == 5; }
inline bool isManagementFrame(const Dot11FrameInfo& f) { return f.type == 0; }
inline bool isControlFrame(const Dot11FrameInfo& f) { return f.type == 1; }
inline bool isDataFrame(const Dot11FrameInfo& f) { return f.type == 2; }

struct BeaconBody {
    uint64_t timestamp = 0;
    uint16_t beaconInterval = 0;
    uint16_t capability = 0;
    const uint8_t* ies = nullptr;
    size_t iesLength = 0;
};

bool parseBeaconOrProbeResponse(const uint8_t* data, size_t len, const Dot11FrameInfo& hdr, BeaconBody& out);
bool parseProbeRequestIes(const uint8_t* data, size_t len, const Dot11FrameInfo& hdr, const uint8_t*& ies,
                          size_t& iesLength);

enum class DataRole { None, ToAp, FromAp, Ibss, Wds };

// Determine the BSSID and client address of a data frame from the DS bits.
DataRole classifyDataFrame(const Dot11FrameInfo& hdr, Mac& bssid, Mac& client);

} // namespace wifi

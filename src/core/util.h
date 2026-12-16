#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace wifi {

using Mac = std::array<uint8_t, 6>;

// ---------- MAC addresses ----------
std::string macToString(const Mac& mac);
bool macFromString(const std::string& text, Mac& out);
bool isMulticastMac(const Mac& mac);
bool isZeroMac(const Mac& mac);
bool isBroadcastMac(const Mac& mac);

// ---------- Strings / parsing ----------
std::string toLowerAscii(std::string s);
std::string trim(const std::string& s);
std::vector<std::string> splitArgs(const std::string& line);
bool parseLong(const std::string& s, long long& out);
bool parseDoubleStrict(const std::string& s, double& out);
bool parseHexU32(const std::string& s, uint32_t& out);

// ---------- Hex / text safety ----------
std::string hexU8(uint8_t value);
std::string hexBytes(const uint8_t* data, size_t len, size_t maxBytes = static_cast<size_t>(-1));
std::string hexBytes(const std::vector<uint8_t>& data, size_t maxBytes = static_cast<size_t>(-1));
std::string hexCompact(const uint8_t* data, size_t len);

// Keep valid printable UTF-8, escape control / invalid / bidi bytes so that
// untrusted SSIDs and vendor strings cannot inject terminal escape sequences.
std::string sanitizeBytes(const uint8_t* data, size_t len);
std::string sanitizeString(const std::string& s);
std::string formatSsid(const std::vector<uint8_t>& ssid);
bool isEmptySsid(const std::vector<uint8_t>& ssid);

// ---------- Display width (UTF-8, approximate) ----------
size_t displayWidth(const std::string& utf8);
std::string truncateWidth(const std::string& s, size_t maxWidth, const std::string& ellipsis = "...");
std::string padRight(const std::string& s, size_t width);
std::string padLeft(const std::string& s, size_t width);

// ---------- Time / formatting ----------
std::string formatAgeMs(uint64_t ms);
std::string formatDuration(double seconds);
std::string isoUtcNow();
uint64_t steadyMs();
uint64_t wallClockMs();

// ---------- Wi-Fi channel helpers ----------
int bandFromFrequency(uint32_t mhz);            // 2, 5, 6 or 0
int channelFromFrequency(uint32_t mhz);         // 0 if unknown
uint32_t frequencyFromChannel(int band, int channel);
std::string bandLabel(int band);                // "2.4 GHz", "5 GHz", "6 GHz", "?"
int qualityFromRssi(int dbm);                   // 0..100
int rssiFromQuality(int percent);               // approximate dBm

} // namespace wifi

#include "util.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <limits>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <chrono>
#endif

namespace wifi {

namespace {

int hexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void appendEscapedByte(std::string& out, uint8_t b) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "\\x%02X", static_cast<unsigned>(b));
    out += buf;
}

// Decode one UTF-8 code point starting at data[i]. Returns the number of bytes
// consumed (0 if invalid). Sets cp to the code point.
size_t decodeUtf8(const uint8_t* data, size_t len, size_t i, uint32_t& cp) {
    const uint8_t b0 = data[i];
    if (b0 < 0x80) {
        cp = b0;
        return 1;
    }
    size_t need = 0;
    uint32_t value = 0;
    uint32_t minimum = 0;
    if ((b0 & 0xE0) == 0xC0) {
        need = 2;
        value = b0 & 0x1F;
        minimum = 0x80;
    } else if ((b0 & 0xF0) == 0xE0) {
        need = 3;
        value = b0 & 0x0F;
        minimum = 0x800;
    } else if ((b0 & 0xF8) == 0xF0) {
        need = 4;
        value = b0 & 0x07;
        minimum = 0x10000;
    } else {
        return 0;
    }
    if (i + need > len) return 0;
    for (size_t k = 1; k < need; ++k) {
        const uint8_t b = data[i + k];
        if ((b & 0xC0) != 0x80) return 0;
        value = (value << 6) | (b & 0x3F);
    }
    if (value < minimum || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) return 0;
    cp = value;
    return need;
}

bool isCombining(uint32_t cp) {
    return (cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x1AB0 && cp <= 0x1AFF) ||
           (cp >= 0x1DC0 && cp <= 0x1DFF) || (cp >= 0x20D0 && cp <= 0x20FF) ||
           (cp >= 0xFE20 && cp <= 0xFE2F);
}

bool isWide(uint32_t cp) {
    return (cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) ||
           (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
           (cp >= 0xFE30 && cp <= 0xFE4F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
           (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1FAFF) ||
           (cp >= 0x20000 && cp <= 0x3FFFD);
}

bool isUnsafeControl(uint32_t cp) {
    if (cp < 0x20 || cp == 0x7F) return true;
    if (cp >= 0x80 && cp <= 0x9F) return true;
    // Bidi overrides / isolates / marks can visually spoof names.
    if (cp >= 0x202A && cp <= 0x202E) return true;
    if (cp >= 0x2066 && cp <= 0x2069) return true;
    if (cp == 0x200E || cp == 0x200F) return true;
    return false;
}

std::string escapeCodePoint(uint32_t cp) {
    char buf[16];
    if (cp <= 0xFFFF) {
        std::snprintf(buf, sizeof(buf), "\\u%04X", static_cast<unsigned>(cp));
    } else {
        std::snprintf(buf, sizeof(buf), "\\U%08X", static_cast<unsigned>(cp));
    }
    return buf;
}

} // namespace

// ---------------------------------------------------------------------------
// MAC
// ---------------------------------------------------------------------------
std::string macToString(const Mac& mac) {
    char buf[20];
    std::snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3],
                  mac[4], mac[5]);
    return buf;
}

bool macFromString(const std::string& text, Mac& out) {
    int nibbles[12];
    int count = 0;
    for (char c : text) {
        if (c == ':' || c == '-' || c == '.' || c == ' ') continue;
        const int n = hexNibble(c);
        if (n < 0) return false;
        if (count < 12) nibbles[count] = n;
        ++count;
    }
    if (count != 12) return false;
    for (int i = 0; i < 6; ++i) out[i] = static_cast<uint8_t>((nibbles[2 * i] << 4) | nibbles[2 * i + 1]);
    return true;
}

bool isMulticastMac(const Mac& mac) { return (mac[0] & 0x01) != 0; }

bool isZeroMac(const Mac& mac) {
    for (uint8_t b : mac)
        if (b != 0) return false;
    return true;
}

bool isBroadcastMac(const Mac& mac) {
    for (uint8_t b : mac)
        if (b != 0xFF) return false;
    return true;
}

// ---------------------------------------------------------------------------
// Strings
// ---------------------------------------------------------------------------
std::string toLowerAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

std::string trim(const std::string& s) {
    size_t a = 0;
    size_t b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::vector<std::string> splitArgs(const std::string& line) {
    std::vector<std::string> args;
    std::string current;
    bool inToken = false;
    char quote = 0;
    bool escaped = false;
    for (char c : line) {
        if (escaped) {
            current.push_back(c);
            inToken = true;
            escaped = false;
            continue;
        }
        if (c == '\\' && quote != '\'') {
            escaped = true;
            inToken = true;
            continue;
        }
        if (quote != 0) {
            if (c == quote) {
                quote = 0;
            } else {
                current.push_back(c);
            }
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = c;
            inToken = true;
            continue;
        }
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (inToken) {
                args.push_back(current);
                current.clear();
                inToken = false;
            }
            continue;
        }
        current.push_back(c);
        inToken = true;
    }
    if (escaped) current.push_back('\\');
    if (inToken) args.push_back(current);
    return args;
}

bool parseLong(const std::string& s, long long& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    errno = 0;
    const long long v = std::strtoll(s.c_str(), &end, 0);
    if (errno != 0 || end == s.c_str() || *end != '\0') return false;
    out = v;
    return true;
}

bool parseDoubleStrict(const std::string& s, double& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    errno = 0;
    const double v = std::strtod(s.c_str(), &end);
    if (errno != 0 || end == s.c_str() || *end != '\0' || !std::isfinite(v)) return false;
    out = v;
    return true;
}

bool parseHexU32(const std::string& s, uint32_t& out) {
    if (s.empty()) return false;
    std::string t = s;
    if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) t = t.substr(2);
    if (t.empty() || t.size() > 8) return false;
    uint32_t v = 0;
    for (char c : t) {
        const int n = hexNibble(c);
        if (n < 0) return false;
        v = (v << 4) | static_cast<uint32_t>(n);
    }
    out = v;
    return true;
}

// ---------------------------------------------------------------------------
// Hex / text safety
// ---------------------------------------------------------------------------
std::string hexU8(uint8_t value) {
    char buf[4];
    std::snprintf(buf, sizeof(buf), "%02X", static_cast<unsigned>(value));
    return buf;
}

std::string hexBytes(const uint8_t* data, size_t len, size_t maxBytes) {
    std::string out;
    if (!data) return out;
    const size_t n = std::min(len, maxBytes);
    out.reserve(n * 3);
    for (size_t i = 0; i < n; ++i) {
        if (i) out.push_back(' ');
        out += hexU8(data[i]);
    }
    if (n < len) {
        out += " ... (+";
        out += std::to_string(len - n);
        out += " bytes)";
    }
    return out;
}

std::string hexBytes(const std::vector<uint8_t>& data, size_t maxBytes) {
    return hexBytes(data.data(), data.size(), maxBytes);
}

std::string hexCompact(const uint8_t* data, size_t len) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(digits[data[i] >> 4]);
        out.push_back(digits[data[i] & 0x0F]);
    }
    return out;
}

std::string sanitizeBytes(const uint8_t* data, size_t len) {
    std::string out;
    if (!data) return out;
    size_t i = 0;
    while (i < len) {
        uint32_t cp = 0;
        const size_t used = decodeUtf8(data, len, i, cp);
        if (used == 0) {
            appendEscapedByte(out, data[i]);
            ++i;
            continue;
        }
        if (used == 1) {
            if (cp >= 0x20 && cp < 0x7F) {
                out.push_back(static_cast<char>(cp));
            } else {
                appendEscapedByte(out, data[i]);
            }
        } else if (isUnsafeControl(cp)) {
            if (cp <= 0xFF) {
                appendEscapedByte(out, static_cast<uint8_t>(cp));
            } else {
                out += escapeCodePoint(cp);
            }
        } else {
            out.append(reinterpret_cast<const char*>(data + i), used);
        }
        i += used;
    }
    return out;
}

std::string sanitizeString(const std::string& s) {
    return sanitizeBytes(reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

bool isEmptySsid(const std::vector<uint8_t>& ssid) {
    if (ssid.empty()) return true;
    bool allZero = true;
    for (uint8_t b : ssid) {
        if (b != 0) {
            allZero = false;
            break;
        }
    }
    return allZero;
}

std::string formatSsid(const std::vector<uint8_t>& ssid) {
    if (isEmptySsid(ssid)) return "<Hidden>";
    return sanitizeBytes(ssid.data(), ssid.size());
}

// ---------------------------------------------------------------------------
// Display width
// ---------------------------------------------------------------------------
size_t displayWidth(const std::string& utf8) {
    const auto* data = reinterpret_cast<const uint8_t*>(utf8.data());
    size_t width = 0;
    size_t i = 0;
    while (i < utf8.size()) {
        uint32_t cp = 0;
        size_t used = decodeUtf8(data, utf8.size(), i, cp);
        if (used == 0) {
            ++i;
            ++width;
            continue;
        }
        i += used;
        if (isCombining(cp)) continue;
        width += isWide(cp) ? 2 : 1;
    }
    return width;
}

std::string truncateWidth(const std::string& s, size_t maxWidth, const std::string& ellipsis) {
    if (displayWidth(s) <= maxWidth) return s;
    const size_t ellipsisWidth = displayWidth(ellipsis);
    const size_t budget = maxWidth > ellipsisWidth ? maxWidth - ellipsisWidth : 0;
    const auto* data = reinterpret_cast<const uint8_t*>(s.data());
    std::string out;
    size_t width = 0;
    size_t i = 0;
    while (i < s.size()) {
        uint32_t cp = 0;
        size_t used = decodeUtf8(data, s.size(), i, cp);
        if (used == 0) {
            used = 1;
            cp = data[i];
        }
        const size_t w = isCombining(cp) ? 0 : (isWide(cp) ? 2 : 1);
        if (width + w > budget) break;
        out.append(s, i, used);
        width += w;
        i += used;
    }
    out += ellipsis;
    return out;
}

std::string padRight(const std::string& s, size_t width) {
    const size_t w = displayWidth(s);
    if (w >= width) return s;
    return s + std::string(width - w, ' ');
}

std::string padLeft(const std::string& s, size_t width) {
    const size_t w = displayWidth(s);
    if (w >= width) return s;
    return std::string(width - w, ' ') + s;
}

// ---------------------------------------------------------------------------
// Time / formatting
// ---------------------------------------------------------------------------
std::string formatAgeMs(uint64_t ms) {
    char buf[64];
    if (ms < 1000) {
        std::snprintf(buf, sizeof(buf), "%llu ms", static_cast<unsigned long long>(ms));
    } else if (ms < 60000) {
        std::snprintf(buf, sizeof(buf), "%.1f s", static_cast<double>(ms) / 1000.0);
    } else if (ms < 3600000) {
        const uint64_t s = ms / 1000;
        std::snprintf(buf, sizeof(buf), "%llu min %llu s", static_cast<unsigned long long>(s / 60),
                      static_cast<unsigned long long>(s % 60));
    } else {
        const uint64_t m = ms / 60000;
        std::snprintf(buf, sizeof(buf), "%llu h %llu min", static_cast<unsigned long long>(m / 60),
                      static_cast<unsigned long long>(m % 60));
    }
    return buf;
}

std::string formatDuration(double seconds) {
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%.1f s", seconds);
    return buf;
}

std::string isoUtcNow() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

uint64_t steadyMs() {
#if defined(_WIN32)
    return static_cast<uint64_t>(GetTickCount64());
#else
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
#endif
}

uint64_t wallClockMs() {
#if defined(_WIN32)
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER li;
    li.LowPart = ft.dwLowDateTime;
    li.HighPart = ft.dwHighDateTime;
    const uint64_t hundredNs = li.QuadPart;
    const uint64_t epochDiff = 116444736000000000ULL;
    if (hundredNs < epochDiff) return 0;
    return (hundredNs - epochDiff) / 10000ULL;
#else
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
#endif
}

// ---------------------------------------------------------------------------
// Channel helpers
// ---------------------------------------------------------------------------
int bandFromFrequency(uint32_t mhz) {
    if (mhz >= 2400 && mhz < 2500) return 2;
    if (mhz >= 4900 && mhz < 5925) return 5;
    if (mhz >= 5925 && mhz <= 7125) return 6;
    return 0;
}

int channelFromFrequency(uint32_t mhz) {
    if (mhz == 2484) return 14;
    if (mhz >= 2412 && mhz <= 2472) return static_cast<int>((mhz - 2407) / 5);
    if (mhz >= 5000 && mhz <= 5900) {
        const int ch = static_cast<int>((mhz - 5000) / 5);
        return ch > 0 ? ch : 0;
    }
    if (mhz >= 5925 && mhz <= 7125) {
        const int ch = static_cast<int>((mhz - 5950) / 5);
        return ch > 0 ? ch : 0;
    }
    return 0;
}

uint32_t frequencyFromChannel(int band, int channel) {
    if (band == 2) {
        if (channel == 14) return 2484;
        if (channel >= 1 && channel <= 13) return static_cast<uint32_t>(2407 + 5 * channel);
    } else if (band == 5) {
        if (channel > 0 && channel <= 180) return static_cast<uint32_t>(5000 + 5 * channel);
    } else if (band == 6) {
        if (channel > 0) return static_cast<uint32_t>(5950 + 5 * channel);
    }
    return 0;
}

std::string bandLabel(int band) {
    switch (band) {
        case 2: return "2.4 GHz";
        case 5: return "5 GHz";
        case 6: return "6 GHz";
        default: return "?";
    }
}

int qualityFromRssi(int dbm) {
    if (dbm <= -100) return 0;
    if (dbm >= -50) return 100;
    return 2 * (dbm + 100);
}

int rssiFromQuality(int percent) {
    if (percent < 0) return -100;
    if (percent > 100) percent = 100;
    return percent / 2 - 100;
}

} // namespace wifi

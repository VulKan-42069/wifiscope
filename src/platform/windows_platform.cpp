#include "platform.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wlanapi.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include "core/ie_parser.h"
#include "core/oui.h"
#include "core/util.h"
#include "monitor/monitor.h"

namespace wifi {
namespace {

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
std::string wideToUtf8(const wchar_t* s, size_t maxChars) {
    if (!s) return {};
    size_t len = 0;
    while (len < maxChars && s[len] != 0) ++len;
    if (len == 0) return {};
    const int need = WideCharToMultiByte(CP_UTF8, 0, s, static_cast<int>(len), nullptr, 0, nullptr, nullptr);
    if (need <= 0) return {};
    std::string out(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, static_cast<int>(len), out.data(), need, nullptr, nullptr);
    return out;
}

std::string winErrorText(DWORD code) {
    char* buffer = nullptr;
    const DWORD len = FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                          FORMAT_MESSAGE_IGNORE_INSERTS,
                                      nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                      reinterpret_cast<LPSTR>(&buffer), 0, nullptr);
    std::string text = (len && buffer) ? std::string(buffer, len) : std::string();
    if (buffer) LocalFree(buffer);
    while (!text.empty() && (text.back() == '\r' || text.back() == '\n' || text.back() == ' ' ||
                             text.back() == '.')) {
        text.pop_back();
    }
    if (text.empty()) text = "Windows error " + std::to_string(code);
    return text;
}

std::string wlanError(DWORD rc) {
    std::string msg = winErrorText(rc) + " (code " + std::to_string(rc) + ")";
    if (rc == ERROR_ACCESS_DENIED) {
        msg += ". Windows denied Wi-Fi access. Enable the Location service and desktop-app location access: "
               "Settings > Privacy & security > Location > Let desktop apps access your location. "
               "WiFiScope falls back to netsh scan data when this is unavailable.";
    }
#ifdef ERROR_NDIS_DOT11_POWER_STATE_INVALID
    if (rc == ERROR_NDIS_DOT11_POWER_STATE_INVALID) msg += ". The Wi-Fi radio is switched off.";
#endif
    if (rc == ERROR_SERVICE_NOT_ACTIVE || rc == ERROR_NOT_SUPPORTED) {
        msg += ". The WLAN AutoConfig (Wlansvc) service may be stopped.";
    }
    return msg;
}

std::string guidToString(const GUID& g) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X",
                  static_cast<unsigned long>(g.Data1), g.Data2, g.Data3, g.Data4[0], g.Data4[1],
                  g.Data4[2], g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return buf;
}

bool parseHexGroup(const std::string& s, size_t pos, size_t len, unsigned long& value) {
    if (pos + len > s.size() || len == 0 || len > 8) return false;
    unsigned long v = 0;
    for (size_t i = 0; i < len; ++i) {
        const char c = s[pos + i];
        unsigned digit = 0;
        if (c >= '0' && c <= '9') digit = static_cast<unsigned>(c - '0');
        else if (c >= 'a' && c <= 'f') digit = static_cast<unsigned>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') digit = static_cast<unsigned>(c - 'A' + 10);
        else return false;
        v = (v << 4) | digit;
    }
    value = v;
    return true;
}

bool guidFromString(const std::string& text, GUID& g) {
    std::string s = trim(text);
    if (s.size() == 38 && s.front() == '{' && s.back() == '}') s = s.substr(1, 36);
    if (s.size() != 36) return false;
    if (s[8] != '-' || s[13] != '-' || s[18] != '-' || s[23] != '-') return false;
    unsigned long d1 = 0, d2 = 0, d3 = 0, x1 = 0, x2 = 0, x3 = 0, x4 = 0;
    if (!parseHexGroup(s, 0, 8, d1) || !parseHexGroup(s, 9, 4, d2) || !parseHexGroup(s, 14, 4, d3) ||
        !parseHexGroup(s, 19, 4, x1) || !parseHexGroup(s, 24, 4, x2) || !parseHexGroup(s, 28, 4, x3) ||
        !parseHexGroup(s, 32, 4, x4)) {
        return false;
    }
    g.Data1 = static_cast<unsigned long>(d1);
    g.Data2 = static_cast<unsigned short>(d2);
    g.Data3 = static_cast<unsigned short>(d3);
    g.Data4[0] = static_cast<unsigned char>((x1 >> 8) & 0xFF);
    g.Data4[1] = static_cast<unsigned char>(x1 & 0xFF);
    g.Data4[2] = static_cast<unsigned char>((x2 >> 8) & 0xFF);
    g.Data4[3] = static_cast<unsigned char>(x2 & 0xFF);
    g.Data4[4] = static_cast<unsigned char>((x3 >> 8) & 0xFF);
    g.Data4[5] = static_cast<unsigned char>(x3 & 0xFF);
    g.Data4[6] = static_cast<unsigned char>((x4 >> 8) & 0xFF);
    g.Data4[7] = static_cast<unsigned char>(x4 & 0xFF);
    return true;
}

std::string phyNameFromType(int type) {
    switch (type) {
        case 1: return "FHSS";
        case 2: return "DSSS";
        case 3: return "IR";
        case 4: return "802.11a";
        case 5: return "802.11b";
        case 6: return "802.11g";
        case 7: return "802.11n";
        case 8: return "802.11ac";
        case 9: return "802.11ad";
        case 10: return "802.11ax";
        case 11: return "802.11be";
        default: return "Unknown";
    }
}

int phyRank(int type) {
    switch (type) {
        case 4: return 2;
        case 5: return 1;
        case 6: return 3;
        case 7: return 4;
        case 8: return 5;
        case 10: return 6;
        case 11: return 7;
        case 9: return 5;
        default: return 0;
    }
}

std::string authName(int algo) {
    switch (algo) {
        case 1: return "Open";
        case 2: return "Shared Key";
        case 3: return "WPA-Enterprise";
        case 4: return "WPA-Personal";
        case 5: return "WPA-None";
        case 6: return "WPA2-Enterprise";
        case 7: return "WPA2-Personal";
        case 8: return "WPA3-Enterprise 192-bit";
        case 9: return "WPA3-Personal";
        case 10: return "Enhanced Open (OWE)";
        case 11: return "WPA3-Enterprise";
        default: return "Auth " + std::to_string(algo);
    }
}

std::string cipherName(int cipher) {
    switch (cipher) {
        case 0: return "None";
        case 1: return "WEP-40";
        case 2: return "TKIP";
        case 4: return "CCMP-128";
        case 5: return "WEP-104";
        case 6: return "BIP-CMAC-128";
        case 8: return "GCMP-128";
        case 9: return "GCMP-256";
        case 10: return "CCMP-256";
        case 11: return "BIP-GMAC-128";
        case 12: return "BIP-GMAC-256";
        case 13: return "BIP-CMAC-256";
        default: return "Cipher " + std::to_string(cipher);
    }
}

std::string interfaceStateName(int state) {
    switch (state) {
        case 0: return "Not ready";
        case 1: return "Connected";
        case 2: return "Ad-hoc network formed";
        case 3: return "Disconnected";
        case 4: return "Disconnecting";
        case 5: return "Associating";
        case 6: return "Discovering";
        case 7: return "Authenticating";
        default: return "State " + std::to_string(state);
    }
}

bool processIsElevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elevation{};
    DWORD size = sizeof(elevation);
    bool elevated = false;
    if (GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size)) {
        elevated = elevation.TokenIsElevated != 0;
    }
    CloseHandle(token);
    return elevated;
}

// ---------------------------------------------------------------------------
// WLAN query helpers
// ---------------------------------------------------------------------------
bool queryInterfaceRaw(HANDLE handle, const GUID& guid, WLAN_INTF_OPCODE opcode, std::vector<uint8_t>& out) {
    DWORD size = 0;
    PVOID data = nullptr;
    const DWORD rc = WlanQueryInterface(handle, &guid, opcode, nullptr, &size, &data, nullptr);
    if (rc != ERROR_SUCCESS || !data) {
        if (data) WlanFreeMemory(data);
        return false;
    }
    out.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    WlanFreeMemory(data);
    return true;
}

template <typename T>
bool queryInterfaceValue(HANDLE handle, const GUID& guid, WLAN_INTF_OPCODE opcode, T& out) {
    std::vector<uint8_t> raw;
    if (!queryInterfaceRaw(handle, guid, opcode, raw)) return false;
    if (raw.size() < sizeof(T)) return false;
    std::memcpy(&out, raw.data(), sizeof(T));
    return true;
}

struct ConnectionData {
    bool connected = false;
    std::vector<uint8_t> ssid;
    Mac bssid{};
    bool hasBssid = false;
    std::string profile;
    std::string phy;
    std::string auth;
    std::string cipher;
    bool securityEnabled = false;
    int signalQuality = -1;
    double rxMbps = 0.0;
    double txMbps = 0.0;
    int channel = 0;
    uint32_t freqMhz = 0;
};

ConnectionData queryConnection(HANDLE handle, const GUID& guid) {
    ConnectionData c;
    std::vector<uint8_t> raw;
    if (!queryInterfaceRaw(handle, guid, wlan_intf_opcode_current_connection, raw)) return c;
    if (raw.size() < sizeof(WLAN_CONNECTION_ATTRIBUTES)) return c;
    WLAN_CONNECTION_ATTRIBUTES attr{};
    std::memcpy(&attr, raw.data(), sizeof(attr));
    if (attr.isState != wlan_interface_state_connected &&
        attr.isState != wlan_interface_state_ad_hoc_network_formed) {
        return c;
    }
    c.connected = true;
    const ULONG len = std::min<ULONG>(attr.wlanAssociationAttributes.dot11Ssid.uSSIDLength,
                                      sizeof(attr.wlanAssociationAttributes.dot11Ssid.ucSSID));
    c.ssid.assign(attr.wlanAssociationAttributes.dot11Ssid.ucSSID,
                  attr.wlanAssociationAttributes.dot11Ssid.ucSSID + len);
    std::copy(std::begin(attr.wlanAssociationAttributes.dot11Bssid),
              std::end(attr.wlanAssociationAttributes.dot11Bssid), c.bssid.begin());
    c.hasBssid = !isZeroMac(c.bssid);
    c.profile = wideToUtf8(attr.strProfileName, 256);
    c.phy = phyNameFromType(static_cast<int>(attr.wlanAssociationAttributes.dot11PhyType));
    c.auth = authName(static_cast<int>(attr.wlanSecurityAttributes.dot11AuthAlgorithm));
    c.cipher = cipherName(static_cast<int>(attr.wlanSecurityAttributes.dot11CipherAlgorithm));
    c.securityEnabled = attr.wlanSecurityAttributes.bSecurityEnabled != FALSE;
    c.signalQuality = static_cast<int>(attr.wlanAssociationAttributes.wlanSignalQuality);
    c.rxMbps = static_cast<double>(attr.wlanAssociationAttributes.ulRxRate) / 1000.0;
    c.txMbps = static_cast<double>(attr.wlanAssociationAttributes.ulTxRate) / 1000.0;
    return c;
}

// ---------------------------------------------------------------------------
// netsh fallback (Windows 11 24H2 gates the Native Wifi APIs behind the
// Location service; netsh still exposes the OS scan cache and connection
// details). Parsing targets the English netsh output.
// ---------------------------------------------------------------------------
std::string stripParenSuffix(const std::string& value) {
    size_t pos = value.find("  (");
    if (pos == std::string::npos) pos = value.find(" (");
    return trim(pos == std::string::npos ? value : value.substr(0, pos));
}

std::string oemToUtf8(const std::string& raw) {
    if (raw.empty()) return {};
    const int wlen = MultiByteToWideChar(CP_OEMCP, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
    if (wlen <= 0) return raw;
    std::wstring wide(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_OEMCP, 0, raw.data(), static_cast<int>(raw.size()), wide.data(), wlen);
    const int ulen = WideCharToMultiByte(CP_UTF8, 0, wide.data(), wlen, nullptr, 0, nullptr, nullptr);
    if (ulen <= 0) return raw;
    std::string out(static_cast<size_t>(ulen), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), wlen, out.data(), ulen, nullptr, nullptr);
    return out;
}

bool runNetsh(const wchar_t* args, std::string& output, std::string* err) {
    wchar_t sysDir[MAX_PATH];
    const UINT n = GetSystemDirectoryW(sysDir, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        if (err) *err = "GetSystemDirectoryW failed";
        return false;
    }
    const std::wstring exe = std::wstring(sysDir, n) + L"\\netsh.exe";
    std::wstring command = L"\"" + exe + L"\" " + args;
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) {
        if (err) *err = "CreatePipe failed (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
    HANDLE nulInput = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nulInput;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cmd(command.begin(), command.end());
    cmd.push_back(0);
    const BOOL started = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                                        nullptr, &si, &pi);
    CloseHandle(writePipe);
    if (nulInput != INVALID_HANDLE_VALUE) CloseHandle(nulInput);
    if (!started) {
        if (err) *err = "CreateProcessW(netsh) failed (" + std::to_string(GetLastError()) + ")";
        CloseHandle(readPipe);
        return false;
    }
    std::string raw;
    char buffer[4096];
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(readPipe, buffer, sizeof(buffer), &got, nullptr) || got == 0) break;
        raw.append(buffer, got);
    }
    WaitForSingleObject(pi.hProcess, 8000);
    DWORD exitCode = 0;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(readPipe);
    output = oemToUtf8(raw);
    if (exitCode != 0 && output.empty()) {
        if (err) *err = "netsh exited with code " + std::to_string(exitCode);
        return false;
    }
    return true;
}

bool splitLabelValue(const std::string& line, std::string& label, std::string& value) {
    const size_t colon = line.find(':');
    if (colon == std::string::npos) return false;
    label = trim(line.substr(0, colon));
    value = trim(line.substr(colon + 1));
    return !label.empty();
}

bool indexedLabel(const std::string& labelLower, const char* word) {
    const std::string w(word);
    if (labelLower.compare(0, w.size(), w) != 0) return false;
    if (labelLower.size() == w.size()) return true;
    if (labelLower[w.size()] != ' ') return false;
    const std::string rest = trim(labelLower.substr(w.size() + 1));
    if (rest.empty()) return true;
    for (char c : rest) {
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    }
    return true;
}

struct NetshInterface {
    std::string name;
    std::string description;
    std::string guid;
    std::string state;
    std::string ssid;
    std::string bssid;
    std::string profile;
    std::string band;
    std::string radioType;
    std::string auth;
    std::string cipher;
    int signal = -1;
    int channel = 0;
    double rxMbps = 0.0;
    double txMbps = 0.0;
};

std::vector<NetshInterface> parseNetshInterfaces(const std::string& text) {
    std::vector<NetshInterface> out;
    NetshInterface current;
    bool have = false;
    auto flush = [&]() {
        if (have && (!current.name.empty() || !current.guid.empty())) out.push_back(current);
        current = NetshInterface{};
        have = false;
    };
    std::istringstream in(text);
    std::string rawLine;
    while (std::getline(in, rawLine)) {
        if (!rawLine.empty() && rawLine.back() == '\r') rawLine.pop_back();
        std::string label;
        std::string value;
        if (!splitLabelValue(rawLine, label, value)) continue;
        const std::string ll = toLowerAscii(label);
        if (ll == "name") {
            flush();
            have = true;
            current.name = value;
        } else if (!have) {
            continue;
        } else if (ll == "description") {
            current.description = value;
        } else if (ll == "guid") {
            current.guid = value;
        } else if (ll == "state") {
            current.state = value;
        } else if (ll == "ssid") {
            current.ssid = value;
        } else if (ll == "ap bssid" || ll == "bssid") {
            current.bssid = value;
        } else if (ll == "profile") {
            current.profile = value;
        } else if (ll == "band") {
            current.band = value;
        } else if (ll == "channel") {
            current.channel = std::atoi(value.c_str());
        } else if (ll == "radio type") {
            current.radioType = value;
        } else if (ll == "authentication") {
            current.auth = stripParenSuffix(value);
        } else if (ll == "cipher") {
            current.cipher = value;
        } else if (ll == "signal") {
            current.signal = std::atoi(value.c_str());
        } else if (ll == "receive rate (mbps)") {
            current.rxMbps = std::atof(value.c_str());
        } else if (ll == "transmit rate (mbps)") {
            current.txMbps = std::atof(value.c_str());
        }
    }
    flush();
    return out;
}

bool findNetshInterface(const InterfaceInfo& info, NetshInterface& out) {
    std::string output;
    std::string err;
    if (!runNetsh(L"wlan show interfaces", output, &err)) return false;
    const std::vector<NetshInterface> list = parseNetshInterfaces(output);
    for (const NetshInterface& n : list) {
        bool match = false;
        if (!n.guid.empty() && toLowerAscii(n.guid) == toLowerAscii(info.id)) match = true;
        if (!match && !n.description.empty() && n.description == info.name) match = true;
        if (!match && !n.name.empty() && n.name == info.name) match = true;
        if (match) {
            out = n;
            return true;
        }
    }
    if (list.size() == 1) {
        out = list[0];
        return true;
    }
    return false;
}

int parseBandText(const std::string& value);

ConnectionData connectionWithNetshFallback(const InterfaceInfo& info, const ConnectionData& native) {
    if (native.connected) return native;
    NetshInterface nsi;
    if (!findNetshInterface(info, nsi)) return native;
    const std::string stateLower = toLowerAscii(nsi.state);
    if (stateLower.find("connected") == std::string::npos || nsi.ssid.empty()) return native;
    ConnectionData c;
    c.connected = true;
    c.ssid.assign(nsi.ssid.begin(), nsi.ssid.end());
    Mac mac{};
    if (macFromString(nsi.bssid, mac) && !isZeroMac(mac)) {
        c.bssid = mac;
        c.hasBssid = true;
    }
    c.profile = nsi.profile;
    c.phy = nsi.radioType;
    c.auth = nsi.auth;
    c.cipher = nsi.cipher;
    c.securityEnabled = !nsi.auth.empty() && toLowerAscii(nsi.auth) != "open";
    c.signalQuality = nsi.signal;
    c.rxMbps = nsi.rxMbps;
    c.txMbps = nsi.txMbps;
    c.channel = nsi.channel;
    const int band = parseBandText(nsi.band);
    if (band != 0 && nsi.channel > 0) c.freqMhz = frequencyFromChannel(band, nsi.channel);
    return c;
}

int parseBandText(const std::string& value) {
    const std::string v = toLowerAscii(value);
    if (v.find("2.4") != std::string::npos) return 2;
    if (v.find("6") != std::string::npos) return 6;
    if (v.find("5") != std::string::npos) return 5;
    return 0;
}

void addRateValue(std::vector<double>& rates, double rate) {
    if (rate <= 0.0) return;
    if (std::find(rates.begin(), rates.end(), rate) == rates.end()) rates.push_back(rate);
}

std::vector<BssEntry> parseNetshNetworks(const std::string& text, std::string* parseError) {
    std::vector<BssEntry> out;
    std::string currentSsid;
    bool haveNetwork = false;
    std::string netType;
    std::string auth;
    std::string cipher;
    BssEntry block;
    bool blockActive = false;

    auto normalize = [](std::vector<double>& v) {
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
    };
    auto flushBlock = [&]() {
        if (!blockActive) return;
        blockActive = false;
        if (!block.hasBssid) return;
        if (block.band == 0) {
            if (block.channel >= 1 && block.channel <= 14) block.band = 2;
            else if (block.channel > 14 && block.channel <= 177) block.band = 5;
        }
        if (block.band != 0 && block.channel > 0) {
            block.frequencyMhz = frequencyFromChannel(block.band, block.channel);
        }
        normalize(block.dec.rates.supported);
        normalize(block.dec.rates.basic);
        if (block.phy.empty()) block.phy = "Unknown";
        block.phyFromOs = true;
        deriveBssFields(block);
        // The OS does not expose channel width for this fallback path.
        block.widthMhz = 0;
        block.width80p80 = false;
        block.centerFreqMhz = 0;
        block.centerFreqSeg1Mhz = 0;
        out.push_back(block);
    };
    auto flushNetwork = [&]() {
        flushBlock();
        currentSsid.clear();
        haveNetwork = false;
        netType.clear();
        auth.clear();
        cipher.clear();
    };

    std::istringstream in(text);
    std::string rawLine;
    while (std::getline(in, rawLine)) {
        if (!rawLine.empty() && rawLine.back() == '\r') rawLine.pop_back();
        std::string label;
        std::string value;
        if (!splitLabelValue(rawLine, label, value)) continue;
        const std::string ll = toLowerAscii(label);
        if (indexedLabel(ll, "ssid")) {
            flushNetwork();
            haveNetwork = true;
            currentSsid = value;
            continue;
        }
        if (indexedLabel(ll, "bssid")) {
            flushBlock();
            if (!haveNetwork) continue;
            block = BssEntry{};
            blockActive = true;
            block.fromScan = true;
            block.ssid.assign(currentSsid.begin(), currentSsid.end());
            block.bssType = netType;
            block.osAuth = auth;
            block.osCipher = cipher;
            block.securityEnabledOs = !auth.empty() && toLowerAscii(auth) != "open";
            block.capability = static_cast<uint16_t>(0x0001 | (block.securityEnabledOs ? 0x0010 : 0));
            block.dec.sec.privacyBit = block.securityEnabledOs;
            Mac mac{};
            if (macFromString(value, mac) && !isZeroMac(mac)) {
                block.bssid = mac;
                block.hasBssid = true;
            }
            continue;
        }
        if (!blockActive) {
            if (ll == "network type") netType = value;
            else if (ll == "authentication") auth = stripParenSuffix(value);
            else if (ll == "encryption") cipher = value;
            continue;
        }
        if (ll == "signal") {
            const int pct = std::max(0, std::min(100, std::atoi(value.c_str())));
            block.signalPercent = pct;
            block.linkQuality = pct;
            block.rssiDbm = rssiFromQuality(pct);
            block.hasRssi = true;
        } else if (ll == "radio type") {
            if (!value.empty()) block.phy = value;
        } else if (ll == "band") {
            block.band = parseBandText(value);
        } else if (ll == "channel") {
            block.channel = std::atoi(value.c_str());
        } else if (ll == "connected stations") {
            block.dec.load.present = true;
            block.dec.load.stationCount = static_cast<uint16_t>(std::max(0, std::min(65535, std::atoi(value.c_str()))));
            block.dec.load.hasAvailableCapacity = false;
        } else if (ll == "channel utilization") {
            if (block.dec.load.present) {
                const int raw = std::max(0, std::min(255, std::atoi(value.c_str())));
                block.dec.load.channelUtilization = static_cast<uint8_t>(raw);
            }
        } else if (ll == "basic rates (mbps)" || ll == "other rates (mbps)") {
            std::istringstream rates(value);
            double rate = 0.0;
            while (rates >> rate) {
                addRateValue(block.dec.rates.supported, rate);
                if (ll == "basic rates (mbps)") addRateValue(block.dec.rates.basic, rate);
            }
        }
    }
    flushNetwork();
    if (out.empty() && parseError) {
        *parseError = "no parsable BSS entries in netsh output (English locale and an active WLAN "
                      "AutoConfig service are required for the netsh fallback)";
    }
    return out;
}

} // namespace

class WindowsPlatform final : public Platform {
public:
    WindowsPlatform() {
        DWORD negotiated = 0;
        DWORD rc = WlanOpenHandle(2, nullptr, &negotiated, &handle_);
        if (rc != ERROR_SUCCESS) {
            handle_ = nullptr;
            openError_ = rc;
            return;
        }
        scanEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        DWORD prev = 0;
        rc = WlanRegisterNotification(handle_, WLAN_NOTIFICATION_SOURCE_ACM, TRUE, &WindowsPlatform::notify,
                                      this, nullptr, &prev);
        if (rc == ERROR_SUCCESS) {
            notificationRegistered_ = true;
        } else {
            notificationError_ = rc;
        }
    }

    ~WindowsPlatform() override {
        if (handle_) {
            if (notificationRegistered_) {
                WlanRegisterNotification(handle_, WLAN_NOTIFICATION_SOURCE_NONE, TRUE, nullptr, nullptr, nullptr,
                                         nullptr);
            }
            WlanCloseHandle(handle_, nullptr);
            handle_ = nullptr;
        }
        if (scanEvent_) {
            CloseHandle(scanEvent_);
            scanEvent_ = nullptr;
        }
    }

    std::string backendName() const override { return "Windows Native Wifi (wlanapi)"; }

    bool available(std::string* err) override {
        if (handle_) return true;
        if (err) *err = wlanError(openError_);
        return false;
    }

    std::vector<InterfaceInfo> interfaces(std::string* err) override {
        std::vector<InterfaceInfo> out;
        if (!handle_) {
            if (err) *err = wlanError(openError_);
            return out;
        }
        PWLAN_INTERFACE_INFO_LIST list = nullptr;
        const DWORD rc = WlanEnumInterfaces(handle_, nullptr, &list);
        if (rc != ERROR_SUCCESS) {
            if (err) *err = wlanError(rc);
            return out;
        }
        for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
            const WLAN_INTERFACE_INFO& src = list->InterfaceInfo[i];
            InterfaceInfo info;
            info.id = guidToString(src.InterfaceGuid);
            info.name = wideToUtf8(src.strInterfaceDescription, 256);
            info.description = info.name;
            info.address = info.id;
            info.mode = "Managed";

            WLAN_INTERFACE_STATE state = src.isState;
            queryInterfaceValue<WLAN_INTERFACE_STATE>(handle_, src.InterfaceGuid, wlan_intf_opcode_interface_state,
                                                     state);
            info.state = interfaceStateName(static_cast<int>(state));

            ConnectionData conn = queryConnection(handle_, src.InterfaceGuid);
            if (!conn.connected && state == wlan_interface_state_connected) {
                conn = connectionWithNetshFallback(info, conn);
            }
            info.connected = conn.connected;
            if (conn.connected) {
                info.connectedSsid = formatSsid(conn.ssid);
                info.connectedBssid = conn.hasBssid ? macToString(conn.bssid) : "";
                info.rxRateMbps = conn.rxMbps;
                info.txRateMbps = conn.txMbps;
                info.signalQuality = conn.signalQuality;
                if (info.state.empty()) info.state = "Connected";
            }

            ULONG channel = 0;
            if (queryInterfaceValue<ULONG>(handle_, src.InterfaceGuid, wlan_intf_opcode_channel_number, channel)) {
                info.channel = static_cast<int>(channel);
            }
            if (info.channel == 0 && conn.channel > 0) info.channel = conn.channel;
            if (info.freqMhz == 0 && conn.freqMhz > 0) info.freqMhz = conn.freqMhz;

            info.radioOn = true;
            std::vector<uint8_t> radioRaw;
            if (queryInterfaceRaw(handle_, src.InterfaceGuid, wlan_intf_opcode_radio_state, radioRaw) &&
                radioRaw.size() >= sizeof(DWORD)) {
                DWORD count = 0;
                std::memcpy(&count, radioRaw.data(), sizeof(count));
                bool anyOn = false;
                const size_t stride = sizeof(WLAN_PHY_RADIO_STATE);
                for (DWORD p = 0; p < count && radioRaw.size() >= sizeof(DWORD) + (p + 1) * stride; ++p) {
                    WLAN_PHY_RADIO_STATE phy{};
                    std::memcpy(&phy, radioRaw.data() + sizeof(DWORD) + p * stride, sizeof(phy));
                    if (phy.dot11HardwareRadioState == dot11_radio_state_on &&
                        phy.dot11SoftwareRadioState == dot11_radio_state_on) {
                        anyOn = true;
                    }
                }
                info.radioOn = anyOn;
            }

            PWLAN_INTERFACE_CAPABILITY cap = nullptr;
            if (WlanGetInterfaceCapability(handle_, &src.InterfaceGuid, nullptr, &cap) == ERROR_SUCCESS && cap) {
                std::vector<std::string> phys;
                const DWORD count = std::min<DWORD>(cap->dwNumberOfSupportedPhys,
                                                    static_cast<DWORD>(WLAN_MAX_PHY_INDEX));
                for (DWORD p = 0; p < count; ++p) {
                    phys.push_back(phyNameFromType(static_cast<int>(cap->dot11PhyTypes[p])));
                }
                if (!phys.empty()) {
                    info.phySummary.clear();
                    for (size_t p = 0; p < phys.size(); ++p) {
                        if (p) info.phySummary += ", ";
                        info.phySummary += phys[p];
                    }
                }
                WlanFreeMemory(cap);
            }
            out.push_back(std::move(info));
        }
        WlanFreeMemory(list);
        return out;
    }

    bool triggerScan(const InterfaceInfo& iface, std::string* err) override {
        if (!handle_) {
            if (err) *err = wlanError(openError_);
            return false;
        }
        GUID guid{};
        if (!guidFromString(iface.id, guid)) {
            if (err) *err = "invalid interface GUID";
            return false;
        }
        {
            std::lock_guard<std::mutex> lock(scanMutex_);
            pendingGuid_ = guid;
            scanPending_ = true;
            scanFailed_ = false;
            if (scanEvent_) ResetEvent(scanEvent_);
        }
        const DWORD rc = WlanScan(handle_, &guid, nullptr, nullptr, nullptr);
        if (rc != ERROR_SUCCESS) {
            std::lock_guard<std::mutex> lock(scanMutex_);
            scanPending_ = false;
            if (err) *err = wlanError(rc);
            return false;
        }
        if (!scanEvent_ || !notificationRegistered_) {
            Sleep(4200);
            std::lock_guard<std::mutex> lock(scanMutex_);
            scanPending_ = false;
            if (err) *err = "scan notifications unavailable; waited 4.2 s and read cached results";
            return true;
        }
        const DWORD waited = WaitForSingleObject(scanEvent_, 5500);
        if (waited != WAIT_OBJECT_0) {
            std::lock_guard<std::mutex> lock(scanMutex_);
            scanPending_ = false;
            if (err) *err = "scan did not finish within 5.5 s; showing cached or partial results";
            return false;
        }
        bool failed = false;
        {
            std::lock_guard<std::mutex> lock(scanMutex_);
            failed = scanFailed_;
        }
        if (failed) {
            if (err) *err = "the Wi-Fi driver reported that the scan failed";
            return false;
        }
        return true;
    }

    std::vector<BssEntry> scanResults(const InterfaceInfo& iface, std::string* err) override {
        std::vector<BssEntry> out;
        if (!handle_) {
            if (err) *err = wlanError(openError_);
            return out;
        }
        GUID guid{};
        if (!guidFromString(iface.id, guid)) {
            if (err) *err = "invalid interface GUID";
            return out;
        }
        ConnectionData conn = queryConnection(handle_, guid);
        if (!conn.connected) conn = connectionWithNetshFallback(iface, conn);
        PWLAN_BSS_LIST list = nullptr;
        const bool forceNetsh = std::getenv("WIFISCOPE_FORCE_NETSH") != nullptr;
        DWORD rc = ERROR_ACCESS_DENIED;
        if (!forceNetsh) {
            rc = WlanGetNetworkBssList(handle_, &guid, nullptr, dot11_BSS_type_any, FALSE, nullptr, &list);
        }
        if (forceNetsh || rc != ERROR_SUCCESS) {
            const std::string nativeErr = forceNetsh ? std::string("forced netsh fallback (WIFISCOPE_FORCE_NETSH)")
                                                     : wlanError(rc);
            std::string netshOut;
            std::string netshErr;
            if (runNetsh(L"wlan show networks mode=bssid", netshOut, &netshErr)) {
                std::string parseErr;
                std::vector<BssEntry> fallback = parseNetshNetworks(netshOut, &parseErr);
                if (!fallback.empty()) {
                    for (auto& b : fallback) {
                        b.connected = conn.connected && b.hasBssid && b.bssid == conn.bssid;
                        if (b.connected && !conn.profile.empty()) {
                            b.hasProfile = true;
                            b.profileName = conn.profile;
                        }
                    }
                    if (err) {
                        *err = (forceNetsh ? std::string("Forced netsh fallback: ") : "Native Wifi BSS list failed (" + winErrorText(rc) + "); ") +
                               "netsh fallback data: basic OS-cached fields only (no IEs, no forced fresh scan).";
                    }
                    return fallback;
                }
                if (err) *err = nativeErr + " (netsh fallback: " + parseErr + ")";
            } else if (err) {
                *err = nativeErr + " (netsh fallback failed: " + netshErr + ")";
            }
            return out;
        }
        ULONG connChannel = 0;
        queryInterfaceValue<ULONG>(handle_, guid, wlan_intf_opcode_channel_number, connChannel);
        if (connChannel == 0 && conn.channel > 0) connChannel = static_cast<ULONG>(conn.channel);

        const uint8_t* bufferStart = reinterpret_cast<const uint8_t*>(list);
        const uint8_t* bufferEnd = bufferStart + list->dwTotalSize;
        const uint64_t nowMs = wallClockMs();

        for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
            const WLAN_BSS_ENTRY* src = &list->wlanBssEntries[i];
            if (reinterpret_cast<const uint8_t*>(src) < bufferStart ||
                reinterpret_cast<const uint8_t*>(src) + sizeof(WLAN_BSS_ENTRY) > bufferEnd) {
                continue;
            }
            BssEntry b;
            const ULONG ssidLen = std::min<ULONG>(src->dot11Ssid.uSSIDLength,
                                                  sizeof(src->dot11Ssid.ucSSID));
            b.ssid.assign(src->dot11Ssid.ucSSID, src->dot11Ssid.ucSSID + ssidLen);
            std::copy(std::begin(src->dot11Bssid), std::end(src->dot11Bssid), b.bssid.begin());
            b.hasBssid = !isZeroMac(b.bssid);
            b.bssType = static_cast<int>(src->dot11BssType) == 1 ? "Infrastructure" : "Ad-hoc (IBSS)";

            b.osPhyType = static_cast<int>(src->dot11BssPhyType);
            b.phy = phyNameFromType(b.osPhyType);
            b.phyFromOs = true;
            b.rssiDbm = src->lRssi;
            b.hasRssi = src->lRssi != 0;
            b.linkQuality = static_cast<int>(src->uLinkQuality);
            b.signalPercent = b.linkQuality;
            if (!b.hasRssi && b.signalPercent > 0) {
                b.rssiDbm = rssiFromQuality(b.signalPercent);
                b.hasRssi = true;
            }
            b.beaconInterval = src->usBeaconPeriod;
            b.tsf = src->ullTimestamp;
            b.capability = src->usCapabilityInformation;
            if (src->ullHostTimestamp != 0) {
                const uint64_t hostMs = src->ullHostTimestamp / 10000ULL;
                if (hostMs >= 11644473600000ULL) {
                    const uint64_t wall = hostMs - 11644473600000ULL;
                    if (nowMs >= wall && nowMs - wall < 7ULL * 24 * 3600 * 1000) {
                        b.ageMs = nowMs - wall;
                        b.hasAge = true;
                    }
                }
            }
            b.frequencyMhz = src->ulChCenterFrequency / 1000UL;

            // Despite the wording of the documentation, Windows reports
            // uRateSetLength as the number of USHORT entries (observed with
            // multiple drivers; the values logically continue past a byte count).
            const ULONG rateCount = std::min<ULONG>(src->wlanRateSet.uRateSetLength, DOT11_RATE_SET_MAX_LENGTH);
            for (ULONG r = 0; r < rateCount; ++r) b.osRateSet.push_back(src->wlanRateSet.usRateSet[r]);

            // The IE blob offset is relative to the start of this WLAN_BSS_ENTRY.
            if (src->ulIeOffset > 0 && src->ulIeSize > 0) {
                const uint8_t* entryStart = reinterpret_cast<const uint8_t*>(src);
                if (entryStart >= bufferStart && src->ulIeOffset <= static_cast<ULONG>(bufferEnd - entryStart) &&
                    src->ulIeSize <= static_cast<ULONG>(bufferEnd - entryStart) - src->ulIeOffset) {
                    const uint8_t* ie = entryStart + src->ulIeOffset;
                    b.ieBlob.assign(ie, ie + src->ulIeSize);
                    std::string ieErr;
                    decodeIeBlob(b.ieBlob, b.dec, b.ies, &ieErr);
                    b.ieDecodeFailed = !ieErr.empty();
                    b.ieDecodeError = ieErr;
                }
            }
            deriveBssFields(b);
            out.push_back(std::move(b));
        }
        WlanFreeMemory(list);

        // Connection-only entry, if the BSS list did not include the current AP.
        if (conn.connected) {
            bool found = false;
            for (const auto& b : out) {
                if (b.hasBssid && b.bssid == conn.bssid) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                BssEntry b;
                b.ssid = conn.ssid;
                b.bssid = conn.bssid;
                b.hasBssid = conn.hasBssid;
                b.fromScan = true;
                b.phy = conn.phy;
                b.phyFromOs = true;
                b.signalPercent = conn.signalQuality;
                if (conn.signalQuality >= 0) {
                    b.rssiDbm = rssiFromQuality(conn.signalQuality);
                    b.hasRssi = true;
                }
                b.securityEnabledOs = conn.securityEnabled;
                b.osAuth = conn.auth;
                b.osCipher = conn.cipher;
                b.connected = true;
                b.hasProfile = !conn.profile.empty();
                b.profileName = conn.profile;
                b.channel = static_cast<int>(connChannel);
                b.frequencyMhz = conn.freqMhz;
                b.bssType = "Infrastructure";
                deriveBssFields(b);
                out.push_back(std::move(b));
            }
        }

        // Merge the WLAN_AVAILABLE_NETWORK list (profile, connectability, OS auth hints).
        PWLAN_AVAILABLE_NETWORK_LIST avail = nullptr;
        rc = WlanGetAvailableNetworkList(handle_, &guid, 0, nullptr, &avail);
        if (rc == ERROR_SUCCESS && avail) {
            for (DWORD i = 0; i < avail->dwNumberOfItems; ++i) {
                const WLAN_AVAILABLE_NETWORK& an = avail->Network[i];
                std::vector<uint8_t> ssid(an.dot11Ssid.ucSSID,
                                          an.dot11Ssid.ucSSID +
                                              std::min<ULONG>(an.dot11Ssid.uSSIDLength,
                                                              sizeof(an.dot11Ssid.ucSSID)));
                int bestPhy = -1;
                DOT11_PHY_TYPE bestPhyType = an.dot11PhyTypes[0];
                const DWORD phyCount = std::min<DWORD>(an.uNumberOfPhyTypes, WLAN_MAX_PHY_TYPE_NUMBER);
                for (DWORD p = 0; p < phyCount; ++p) {
                    const int rank = phyRank(static_cast<int>(an.dot11PhyTypes[p]));
                    if (rank > bestPhy) {
                        bestPhy = rank;
                        bestPhyType = an.dot11PhyTypes[p];
                    }
                }
                auto apply = [&](BssEntry& b) {
                    b.availableListed = true;
                    if (b.signalPercent < 0 && an.wlanSignalQuality > 0) {
                        b.signalPercent = static_cast<int>(an.wlanSignalQuality);
                    }
                    b.securityEnabledOs = an.bSecurityEnabled != FALSE;
                    b.osAuth = authName(static_cast<int>(an.dot11DefaultAuthAlgorithm));
                    b.osCipher = cipherName(static_cast<int>(an.dot11DefaultCipherAlgorithm));
                    b.osFlags = an.dwFlags;
                    b.hasProfile = (an.dwFlags & WLAN_AVAILABLE_NETWORK_HAS_PROFILE) != 0 ||
                                   an.strProfileName[0] != 0;
                    if (an.strProfileName[0] != 0) b.profileName = wideToUtf8(an.strProfileName, 256);
                    b.connectable = an.bNetworkConnectable != FALSE;
                    b.bssType = static_cast<int>(an.dot11BssType) == 1 ? "Infrastructure" : "Ad-hoc (IBSS)";
                    if (b.phy.empty() || !b.phyFromOs) {
                        b.phy = phyNameFromType(static_cast<int>(bestPhyType));
                    }
                    b.osPhyType = static_cast<int>(bestPhyType);
                    deriveBssFields(b);
                };
                bool matched = false;
                for (auto& b : out) {
                    if (b.ssid == ssid) {
                        apply(b);
                        matched = true;
                    }
                }
                if (!matched) {
                    BssEntry b;
                    b.ssid = ssid;
                    b.fromScan = true;
                    b.phy = phyNameFromType(static_cast<int>(bestPhyType));
                    b.phyFromOs = true;
                    b.osPhyType = static_cast<int>(bestPhyType);
                    b.bssType = static_cast<int>(an.dot11BssType) == 1 ? "Infrastructure" : "Ad-hoc (IBSS)";
                    apply(b);
                    out.push_back(std::move(b));
                }
            }
            WlanFreeMemory(avail);
        }

        // Mark the connected BSS last so that multiple BSSIDs with the same SSID do
        // not all get the connected marker.
        for (auto& b : out) {
            b.connected = conn.connected && b.hasBssid && b.bssid == conn.bssid;
            if (b.connected && conn.signalQuality >= 0) {
                b.signalPercent = conn.signalQuality;
                b.linkQuality = conn.signalQuality;
            }
            if (b.connected && b.profileName.empty() && !conn.profile.empty()) b.profileName = conn.profile;
        }

        if (err) err->clear();
        return out;
    }

    bool monitorAvailable(std::string* reason) const override { return windowsMonitorAvailable(reason); }

    bool runMonitor(const InterfaceInfo& iface, const MonitorOptions& opts, MonitorEngine& engine,
                    std::string* err) override {
        return runWindowsMonitor(iface, opts, engine, err);
    }

    bool isElevated() const override { return processIsElevated(); }
    bool scanNeedsRoot() const override { return false; }

private:
    static VOID CALLBACK notify(PWLAN_NOTIFICATION_DATA data, PVOID context) {
        auto* self = static_cast<WindowsPlatform*>(context);
        if (!self || !data) return;
        if ((data->NotificationSource & WLAN_NOTIFICATION_SOURCE_ACM) == 0) return;
        const bool complete = data->NotificationCode == wlan_notification_acm_scan_complete;
        const bool fail = data->NotificationCode == wlan_notification_acm_scan_fail;
        if (!complete && !fail) return;
        bool signal = false;
        {
            std::lock_guard<std::mutex> lock(self->scanMutex_);
            if (!self->scanPending_) return;
            const bool zeroGuid = data->InterfaceGuid.Data1 == 0 && data->InterfaceGuid.Data2 == 0 &&
                                  data->InterfaceGuid.Data3 == 0 && data->InterfaceGuid.Data4[0] == 0 &&
                                  data->InterfaceGuid.Data4[1] == 0 && data->InterfaceGuid.Data4[2] == 0 &&
                                  data->InterfaceGuid.Data4[3] == 0 && data->InterfaceGuid.Data4[4] == 0 &&
                                  data->InterfaceGuid.Data4[5] == 0 && data->InterfaceGuid.Data4[6] == 0 &&
                                  data->InterfaceGuid.Data4[7] == 0;
            if (!zeroGuid && !IsEqualGUID(data->InterfaceGuid, self->pendingGuid_)) return;
            if (fail) self->scanFailed_ = true;
            self->scanPending_ = false;
            signal = true;
        }
        if (signal && self->scanEvent_) SetEvent(self->scanEvent_);
    }

    HANDLE handle_ = nullptr;
    DWORD openError_ = ERROR_SUCCESS;
    HANDLE scanEvent_ = nullptr;
    bool notificationRegistered_ = false;
    DWORD notificationError_ = ERROR_SUCCESS;
    std::mutex scanMutex_;
    bool scanPending_ = false;
    bool scanFailed_ = false;
    GUID pendingGuid_{};
};

std::unique_ptr<Platform> createWindowsPlatform() { return std::make_unique<WindowsPlatform>(); }

} // namespace wifi

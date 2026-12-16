#include "monitor.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace wifi {
namespace {

constexpr int kPcapErrBuf = 256;
constexpr int kDltIeee80211 = 105;
constexpr int kDltIeee80211Radio = 127;

struct Pcap;
using PcapHandle = Pcap;

struct PcapAddr {
    PcapAddr* next;
    void* addr;
    void* netmask;
    void* broadaddr;
    void* dstaddr;
};

struct PcapIf {
    PcapIf* next;
    char* name;
    char* description;
    PcapAddr* addresses;
    unsigned int flags;
};

struct PcapTimeval {
    long tv_sec;
    long tv_usec;
};

struct PcapPkthdr {
    PcapTimeval ts;
    uint32_t caplen;
    uint32_t len;
};

struct PcapApi {
    HMODULE dll = nullptr;
    PcapHandle* (*pcap_create)(const char*, char*) = nullptr;
    int (*pcap_set_snaplen)(PcapHandle*, int) = nullptr;
    int (*pcap_set_promisc)(PcapHandle*, int) = nullptr;
    int (*pcap_set_timeout)(PcapHandle*, int) = nullptr;
    int (*pcap_set_immediate_mode)(PcapHandle*, int) = nullptr;
    int (*pcap_set_rfmon)(PcapHandle*, int) = nullptr;
    int (*pcap_can_set_rfmon)(PcapHandle*) = nullptr;
    int (*pcap_activate)(PcapHandle*) = nullptr;
    int (*pcap_datalink)(PcapHandle*) = nullptr;
    int (*pcap_set_datalink)(PcapHandle*, int) = nullptr;
    const char* (*pcap_geterr)(PcapHandle*) = nullptr;
    const char* (*pcap_statustostr)(int) = nullptr;
    int (*pcap_next_ex)(PcapHandle*, PcapPkthdr**, const unsigned char**) = nullptr;
    void (*pcap_close)(PcapHandle*) = nullptr;
    int (*pcap_findalldevs)(PcapIf**, char*) = nullptr;
    void (*pcap_freealldevs)(PcapIf*) = nullptr;
    const char* (*pcap_lib_version)() = nullptr;
    bool loaded = false;

    template <typename T>
    bool load(T& fn, const char* name) {
        fn = reinterpret_cast<T>(GetProcAddress(dll, name));
        return fn != nullptr;
    }

    ~PcapApi() {
        if (dll) FreeLibrary(dll);
    }
};

std::string lower(const std::string& s) { return toLowerAscii(s); }

std::string pcapErr(const std::string& device, const std::string& message) {
    return "Npcap (" + device + "): " + message;
}

bool loadPcap(PcapApi& api, std::string& err) {
    if (api.loaded) return true;
    wchar_t sysDir[MAX_PATH];
    const UINT n = GetSystemDirectoryW(sysDir, MAX_PATH);
    std::wstring dir;
    if (n > 0 && n < MAX_PATH) {
        dir = std::wstring(sysDir, n) + L"\\Npcap";
    }
    HMODULE dll = nullptr;
    if (!dir.empty()) {
        SetDllDirectoryW(dir.c_str());
        dll = LoadLibraryW(L"wpcap.dll");
    }
    if (!dll) dll = LoadLibraryW(L"wpcap.dll");
    if (dir.size()) SetDllDirectoryW(nullptr);
    if (!dll) {
        err = "Npcap is not installed (wpcap.dll was not found). Install Npcap with "
              "\"Support raw 802.11 traffic (and monitor mode) for wireless adapters\" enabled.";
        return false;
    }
    api.dll = dll;
    const bool ok =
        api.load(api.pcap_create, "pcap_create") && api.load(api.pcap_set_snaplen, "pcap_set_snaplen") &&
        api.load(api.pcap_set_promisc, "pcap_set_promisc") && api.load(api.pcap_set_timeout, "pcap_set_timeout") &&
        api.load(api.pcap_set_rfmon, "pcap_set_rfmon") && api.load(api.pcap_can_set_rfmon, "pcap_can_set_rfmon") &&
        api.load(api.pcap_activate, "pcap_activate") && api.load(api.pcap_datalink, "pcap_datalink") &&
        api.load(api.pcap_geterr, "pcap_geterr") && api.load(api.pcap_statustostr, "pcap_statustostr") &&
        api.load(api.pcap_next_ex, "pcap_next_ex") && api.load(api.pcap_close, "pcap_close") &&
        api.load(api.pcap_findalldevs, "pcap_findalldevs") && api.load(api.pcap_freealldevs, "pcap_freealldevs") &&
        api.load(api.pcap_lib_version, "pcap_lib_version");
    api.load(api.pcap_set_immediate_mode, "pcap_set_immediate_mode");
    api.load(api.pcap_set_datalink, "pcap_set_datalink");
    if (!ok) {
        err = "wpcap.dll does not export the libpcap/Npcap API required for monitor mode.";
        return false;
    }
    const std::string version = api.pcap_lib_version ? api.pcap_lib_version() : "";
    if (version.find("Npcap") == std::string::npos) {
        err = "WinPcap was loaded instead of Npcap (" + version +
              "). Monitor mode requires Npcap; install it without WinPcap compatibility mode or remove WinPcap.";
        return false;
    }
    api.loaded = true;
    return true;
}

bool registryDot11Support(std::string& reason) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\npcap\\Parameters", 0, KEY_READ,
                      &key) != ERROR_SUCCESS) {
        return true; // registry unreadable: let the runtime check decide
    }
    DWORD value = 0;
    DWORD type = 0;
    DWORD size = sizeof(value);
    const LONG rc = RegQueryValueExW(key, L"Dot11Support", nullptr, &type, reinterpret_cast<LPBYTE>(&value), &size);
    RegCloseKey(key);
    if (rc == ERROR_SUCCESS && type == REG_DWORD && value == 0) {
        reason = "Npcap was installed without raw 802.11 support. Re-run the Npcap installer and enable "
                 "\"Support raw 802.11 traffic (and monitor mode) for wireless adapters\".";
        return false;
    }
    return true;
}

bool equalsIgnoreCase(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::string selectDevice(PcapApi& api, const InterfaceInfo& iface, const MonitorOptions& opts, std::string& err) {
    char errbuf[kPcapErrBuf] = {};
    PcapIf* list = nullptr;
    if (api.pcap_findalldevs(&list, errbuf) != 0) {
        err = pcapErr("findalldevs", errbuf[0] ? errbuf : "failed to enumerate capture devices");
        return {};
    }
    std::vector<std::string> names;
    struct DevInfo {
        std::string name;
        std::string description;
    };
    std::vector<DevInfo> devs;
    for (const PcapIf* d = list; d; d = d->next) {
        DevInfo info;
        if (d->name) info.name = d->name;
        if (d->description) info.description = d->description;
        names.push_back(info.name);
        devs.push_back(std::move(info));
    }
    std::string chosen;
    if (!opts.device.empty()) {
        for (const DevInfo& dev : devs) {
            if (equalsIgnoreCase(dev.name, opts.device)) {
                chosen = dev.name;
                break;
            }
        }
        if (chosen.empty()) {
            std::string all;
            for (size_t i = 0; i < names.size(); ++i) {
                if (i) all += ", ";
                all += names[i];
            }
            if (api.pcap_freealldevs) api.pcap_freealldevs(list);
            err = "Npcap device not found: " + opts.device + " (available: " + all + ")";
            return {};
        }
    } else {
        // Prefer the NPF device whose {GUID} matches the WLAN interface GUID.
        const std::string wanted = "\\device\\npf_{" + lower(iface.id) + "}";
        for (const DevInfo& dev : devs) {
            if (lower(dev.name) == wanted) {
                chosen = dev.name;
                break;
            }
        }
        // Fall back to a unique wireless-looking adapter.
        if (chosen.empty()) {
            const std::string ifaceDesc = lower(iface.name);
            std::vector<std::string> candidates;
            for (const DevInfo& dev : devs) {
                const std::string ld = lower(dev.description);
                const std::string ln = lower(dev.name);
                if (ln.find("loopback") != std::string::npos) continue;
                bool looksWireless = ld.find("wi-fi") != std::string::npos || ld.find("wifi") != std::string::npos ||
                                     ld.find("wireless") != std::string::npos || ld.find("wlan") != std::string::npos ||
                                     ld.find("802.11") != std::string::npos;
                bool nameMatches = !ifaceDesc.empty() && !dev.description.empty() &&
                                   (ld.find(ifaceDesc) != std::string::npos || ifaceDesc.find(ld) != std::string::npos);
                if (looksWireless || nameMatches) candidates.push_back(dev.name);
            }
            if (candidates.size() == 1) {
                chosen = candidates[0];
            } else if (candidates.size() > 1) {
                std::string msg = "multiple Npcap wireless devices found; pass --device <name>: ";
                for (size_t i = 0; i < candidates.size(); ++i) {
                    if (i) msg += ", ";
                    msg += candidates[i];
                }
                if (api.pcap_freealldevs) api.pcap_freealldevs(list);
                err = msg;
                return {};
            }
        }
        if (chosen.empty()) {
            std::string msg = "no Npcap wireless capture device matched interface \"" + iface.name +
                              "\" (" + iface.id + "). Available devices: ";
            for (size_t i = 0; i < devs.size(); ++i) {
                if (i) msg += ", ";
                msg += devs[i].name;
                if (!devs[i].description.empty()) msg += " [" + devs[i].description + "]";
            }
            if (api.pcap_freealldevs) api.pcap_freealldevs(list);
            err = msg;
            return {};
        }
    }
    if (api.pcap_freealldevs) api.pcap_freealldevs(list);
    return chosen;
}

} // namespace

bool windowsMonitorAvailable(std::string* reason) {
    std::string regReason;
    if (!registryDot11Support(regReason)) {
        if (reason) *reason = regReason;
        return false;
    }
    PcapApi api;
    std::string err;
    if (!loadPcap(api, err)) {
        if (reason) *reason = err;
        return false;
    }
    if (reason) reason->clear();
    return true;
}

bool runWindowsMonitor(const InterfaceInfo& iface, const MonitorOptions& opts, MonitorEngine& engine,
                       std::string* err) {
    PcapApi api;
    std::string loadErr;
    if (!loadPcap(api, loadErr)) {
        if (err) *err = loadErr;
        return false;
    }
    std::string deviceErr;
    const std::string device = selectDevice(api, iface, opts, deviceErr);
    if (device.empty()) {
        if (err) *err = deviceErr;
        return false;
    }

    char errbuf[kPcapErrBuf] = {};
    PcapHandle* handle = api.pcap_create(device.c_str(), errbuf);
    if (!handle) {
        if (err) *err = pcapErr(device, errbuf[0] ? errbuf : "pcap_create failed");
        return false;
    }
    struct Closer {
        PcapApi& api;
        PcapHandle* h;
        ~Closer() {
            if (h) api.pcap_close(h);
        }
    } closer{api, handle};

    api.pcap_set_snaplen(handle, 65535);
    api.pcap_set_promisc(handle, 0);
    api.pcap_set_timeout(handle, 200);
    if (api.pcap_set_immediate_mode) api.pcap_set_immediate_mode(handle, 1);
    api.pcap_set_rfmon(handle, 1);

    if (api.pcap_can_set_rfmon(handle) != 1) {
        if (err) {
            *err = pcapErr(device,
                           "this adapter/driver cannot enter monitor mode (pcap_can_set_rfmon returned 0). "
                           "Check that Npcap was installed with raw 802.11 support and that the adapter supports "
                           "Network Monitor mode.");
        }
        return false;
    }

    int status = api.pcap_activate(handle);
    if (status < 0) {
        const char* e = api.pcap_geterr ? api.pcap_geterr(handle) : nullptr;
        if (err) *err = pcapErr(device, std::string("pcap_activate failed: ") + (e && *e ? e : "unknown error"));
        return false;
    }
    if (status > 0 && opts.log) {
        opts.log(std::string("[monitor] Npcap warning: ") +
                 (api.pcap_statustostr ? api.pcap_statustostr(status) : "unknown"));
    }

    int datalink = api.pcap_datalink(handle);
    if (datalink != kDltIeee80211Radio && datalink != kDltIeee80211) {
        if (api.pcap_set_datalink) api.pcap_set_datalink(handle, kDltIeee80211Radio);
        datalink = api.pcap_datalink(handle);
    }
    if (datalink != kDltIeee80211Radio && datalink != kDltIeee80211) {
        if (err) {
            *err = pcapErr(device, "unexpected capture link type " + std::to_string(datalink) +
                                       " (expected Radiotap/802.11). The adapter may not be in monitor mode.");
        }
        return false;
    }

    if (opts.log) {
        opts.log("[monitor] Npcap capture on " + device + " (" +
                 std::string(datalink == kDltIeee80211Radio ? "Radiotap + 802.11" : "raw 802.11") + ")");
        if (opts.channel != 0 || opts.freqMhz != 0) {
            opts.log("[monitor] Windows/Npcap captures the adapter's current monitor channel. Change the channel "
                     "with Npcap's WlanHelper.exe (channel/freq) if you need to lock or hop.");
        } else if (opts.hop) {
            opts.log("[monitor] Channel hopping is not automated on Windows; capturing the current monitor "
                     "channel. Use Npcap's WlanHelper.exe to change channels.");
        }
    }

    const uint64_t startMs = steadyMs();
    uint64_t lastHeartbeat = startMs;
    while (true) {
        if (opts.stopRequested && opts.stopRequested()) break;
        const uint64_t now = steadyMs();
        const double elapsed = static_cast<double>(now - startMs) / 1000.0;
        if (opts.durationSec > 0.0 && elapsed >= opts.durationSec) break;

        PcapPkthdr* header = nullptr;
        const unsigned char* data = nullptr;
        const int rc = api.pcap_next_ex(handle, &header, &data);
        if (rc == 1) {
            if (data && header) engine.feedRadiotap(data, header->caplen, 0, 0, false);
        } else if (rc == 0) {
            // timeout
        } else if (rc < 0) {
            if (rc == -2) break; // EOF / offline
            const char* e = api.pcap_geterr ? api.pcap_geterr(handle) : nullptr;
            if (err) *err = pcapErr(device, std::string("capture failed: ") + (e && *e ? e : "unknown error"));
            return false;
        }
        if (opts.log && now - lastHeartbeat >= 5000) {
            lastHeartbeat = now;
            opts.log("[monitor] " + formatDuration(elapsed) + " elapsed, " +
                     std::to_string(engine.summary().totalFrames) + " frames captured");
        }
    }
    if (err) err->clear();
    return true;
}

} // namespace wifi

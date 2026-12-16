#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/model.h"
#include "core/monitor_engine.h"

namespace wifi {

struct InterfaceInfo {
    int nativeIndex = -1;    // Linux ifindex (unused on Windows)
    std::string id;          // Windows interface GUID or Linux interface name
    std::string name;        // friendly name (Windows description / Linux ifname)
    std::string description; // adapter description / wiphy
    std::string mac;         // optional
    std::string state;       // Connected / Disconnected / ...
    std::string mode;        // Managed / Station / Monitor / AP ...
    bool connected = false;
    bool radioOn = true;
    std::string connectedSsid;
    std::string connectedBssid;
    int channel = 0;
    uint32_t freqMhz = 0;
    double rxRateMbps = 0.0;
    double txRateMbps = 0.0;
    int signalQuality = -1;
    std::string phySummary;
    std::string address; // ifindex/wiphy/GUID extra
};

struct MonitorOptions {
    double durationSec = 30.0; // 0 = until stopped
    int channel = 0;           // 0 = channel plan
    uint32_t freqMhz = 0;
    bool hop = false;
    int bandMask = 7; // bit0 2.4 GHz, bit1 5 GHz, bit2 6 GHz
    std::string device; // Windows Npcap device override
    std::function<bool()> stopRequested;
    std::function<void(const std::string&)> log;
};

class Platform {
public:
    virtual ~Platform() = default;
    virtual std::string backendName() const = 0;
    virtual bool available(std::string* err) = 0;
    virtual std::vector<InterfaceInfo> interfaces(std::string* err) = 0;
    virtual bool triggerScan(const InterfaceInfo& iface, std::string* err) = 0;
    virtual std::vector<BssEntry> scanResults(const InterfaceInfo& iface, std::string* err) = 0;
    virtual bool monitorAvailable(std::string* reason) const = 0;
    virtual bool runMonitor(const InterfaceInfo& iface, const MonitorOptions& opts, MonitorEngine& engine,
                            std::string* err) = 0;
    virtual bool isElevated() const = 0;
    virtual bool scanNeedsRoot() const { return false; }
};

std::unique_ptr<Platform> createPlatform();
std::unique_ptr<Platform> createWindowsPlatform();
std::unique_ptr<Platform> createLinuxPlatform();

void sortBssEntries(std::vector<BssEntry>& entries);
int chooseDefaultInterface(const std::vector<InterfaceInfo>& interfaces);
std::vector<uint32_t> monitorChannelPlan(int bandMask);

} // namespace wifi

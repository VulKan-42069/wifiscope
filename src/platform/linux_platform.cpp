#include "platform.h"

#include <unistd.h>

#include "linux_netlink.h"
#include "monitor/monitor.h"

namespace wifi {

class LinuxPlatform final : public Platform {
public:
    LinuxPlatform() {
        std::string err;
        netlink_.open(&err);
    }

    std::string backendName() const override { return "Linux nl80211 (generic netlink)"; }

    bool available(std::string* err) override {
        if (!netlink_.open(err)) return false;
        std::string resolveErr;
        if (!netlink_.resolve(&resolveErr)) {
            if (err) *err = resolveErr;
            return false;
        }
        return true;
    }

    std::vector<InterfaceInfo> interfaces(std::string* err) override {
        std::vector<InterfaceInfo> out;
        netlink_.interfaces(out, err);
        return out;
    }

    bool triggerScan(const InterfaceInfo& iface, std::string* err) override {
        if (iface.nativeIndex < 0) {
            if (err) *err = "interface has no ifindex";
            return false;
        }
        return netlink_.triggerScan(iface.nativeIndex, 8.0, err);
    }

    std::vector<BssEntry> scanResults(const InterfaceInfo& iface, std::string* err) override {
        std::vector<BssEntry> out;
        if (iface.nativeIndex < 0) {
            if (err) *err = "interface has no ifindex";
            return out;
        }
        netlink_.scanDump(iface.nativeIndex, out, err);
        return out;
    }

    bool monitorAvailable(std::string* reason) const override { return linuxMonitorAvailable(reason); }

    bool runMonitor(const InterfaceInfo& iface, const MonitorOptions& opts, MonitorEngine& engine,
                    std::string* err) override {
        return runLinuxMonitor(iface, opts, engine, err);
    }

    bool isElevated() const override { return geteuid() == 0; }
    bool scanNeedsRoot() const override { return true; }

private:
    LinuxNetlink netlink_;
};

std::unique_ptr<Platform> createLinuxPlatform() { return std::make_unique<LinuxPlatform>(); }

} // namespace wifi

#pragma once

#include <string>

#include "core/monitor_engine.h"
#include "platform/platform.h"

namespace wifi {

// Windows (Npcap, loaded dynamically so it stays an optional dependency)
bool windowsMonitorAvailable(std::string* reason);
bool runWindowsMonitor(const InterfaceInfo& iface, const MonitorOptions& opts, MonitorEngine& engine,
                       std::string* err);

// Linux (nl80211 + AF_PACKET, no external tools)
bool linuxMonitorAvailable(std::string* reason);
bool runLinuxMonitor(const InterfaceInfo& iface, const MonitorOptions& opts, MonitorEngine& engine,
                     std::string* err);

} // namespace wifi

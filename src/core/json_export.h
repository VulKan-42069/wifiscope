#pragma once

#include <string>
#include <vector>

#include "model.h"
#include "monitor_engine.h"

namespace wifi {

struct ExportContext {
    std::string tool = "wifiscope";
    std::string version = "1.0.0";
    std::string backend;
    std::string interfaceName;
    std::string interfaceId;
    std::string generatedAt;
    std::vector<BssEntry> entries;
    bool hasMonitor = false;
    MonitorSummary monitor;
};

std::string buildJson(const ExportContext& ctx);
std::string buildCsv(const ExportContext& ctx);

} // namespace wifi

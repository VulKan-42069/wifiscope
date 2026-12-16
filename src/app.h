#pragma once

#include <memory>
#include <string>
#include <vector>

#include "core/json_export.h"
#include "core/model.h"
#include "core/monitor_engine.h"
#include "platform/platform.h"

namespace wifi {

struct AppOptions {
    bool color = true;
    bool ascii = false;
    bool json = false;
    std::string interfaceName;
};

class App {
public:
    explicit App(AppOptions options);
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    int run(const std::vector<std::string>& args);

private:
    bool setup();
    bool refreshInterfaces(bool keepSelection);
    bool applyInterfaceOption();
    int dispatch(const std::vector<std::string>& args);
    int cmdHelp();
    int cmdInterfaces();
    int cmdInterface(const std::vector<std::string>& args);
    int cmdScan();
    int cmdList();
    int cmdShow(const std::vector<std::string>& args);
    int cmdMonitor(const std::vector<std::string>& args);
    int cmdWatch(const std::vector<std::string>& args);
    int cmdExport(const std::vector<std::string>& args);

    void printBanner();
    void printTable();
    void printDetail(size_t index, bool raw);
    void printMonitorSummary(const MonitorSummary& summary) const;
    void printInterfaces();
    void printSelectedInterface() const;
    std::vector<BssEntry> scanNow(bool announce, int* resultCode);
    ExportContext makeContext() const;
    void logLine(const std::string& text) const;
    void outLine(const std::string& text) const;

    AppOptions opts_;
    std::unique_ptr<Platform> platform_;
    std::vector<InterfaceInfo> interfaces_;
    int selected_ = -1;
    std::vector<BssEntry> results_;
    bool hasResults_ = false;
    bool hasMonitor_ = false;
    MonitorSummary lastMonitor_;
};

} // namespace wifi

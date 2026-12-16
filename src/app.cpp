#include "app.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <thread>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <cstring>
#endif

#include "core/ie_parser.h"
#include "core/oui.h"
#include "core/util.h"
#include "ui.h"

namespace wifi {
namespace {

std::atomic<bool> g_stopRequested{false};
std::atomic<bool> g_interruptible{false};

#if defined(_WIN32)
BOOL WINAPI consoleCtrlHandler(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT) {
        if (g_interruptible.load()) {
            g_stopRequested.store(true);
            return TRUE;
        }
        return FALSE;
    }
    return FALSE;
}

class ConsoleCtrlGuard {
public:
    ConsoleCtrlGuard() { installed_ = SetConsoleCtrlHandler(consoleCtrlHandler, TRUE) != 0; }
    ~ConsoleCtrlGuard() {
        if (installed_) SetConsoleCtrlHandler(consoleCtrlHandler, FALSE);
    }

private:
    bool installed_ = false;
};
#else
void sigintHandler(int) {
    if (g_interruptible.load()) g_stopRequested.store(true);
}

class ConsoleCtrlGuard {};
#endif

class InterruptScope {
public:
    InterruptScope() {
        g_stopRequested.store(false);
        g_interruptible.store(true);
#if !defined(_WIN32)
        struct sigaction sa{};
        sa.sa_handler = sigintHandler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = 0;
        installed_ = sigaction(SIGINT, &sa, &old_) == 0;
#endif
    }
    ~InterruptScope() {
        g_interruptible.store(false);
#if !defined(_WIN32)
        if (installed_) sigaction(SIGINT, &old_, nullptr);
#endif
    }
    InterruptScope(const InterruptScope&) = delete;
    InterruptScope& operator=(const InterruptScope&) = delete;

private:
    bool installed_ = false;
#if !defined(_WIN32)
    struct sigaction old_{};
#endif
};

size_t utf8SeqLen(unsigned char c) {
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

std::vector<std::string> wrapText(const std::string& text, size_t width) {
    std::vector<std::string> lines;
    if (text.empty()) {
        lines.push_back("");
        return lines;
    }
    if (width < 8) width = 8;
    size_t i = 0;
    while (i < text.size()) {
        size_t j = i;
        size_t fit = 0;
        size_t lastSpace = std::string::npos;
        while (j < text.size() && text[j] != '\n') {
            const size_t step = utf8SeqLen(static_cast<unsigned char>(text[j]));
            if (j + step > text.size()) break;
            const size_t w = displayWidth(text.substr(j, step));
            if (fit + w > width && j > i) break;
            if (text[j] == ' ' && j > i) lastSpace = j;
            fit += w;
            j += step;
        }
        if (j >= text.size() || text[j] == '\n') {
            lines.push_back(text.substr(i, j - i));
            if (j >= text.size()) break;
            i = j + 1;
            continue;
        }
        size_t cut = j;
        if (lastSpace != std::string::npos && lastSpace > i) cut = lastSpace;
        std::string line = text.substr(i, cut - i);
        while (!line.empty() && line.back() == ' ') line.pop_back();
        lines.push_back(line);
        i = cut;
        while (i < text.size() && text[i] == ' ') ++i;
    }
    if (lines.empty()) lines.push_back("");
    return lines;
}

void printKeyValue(const std::string& label, const std::string& value, size_t labelWidth, ui::Style style,
                   int termWidth) {
    const size_t indent = 2;
    const size_t avail = termWidth > static_cast<int>(indent + labelWidth + 2)
                             ? static_cast<size_t>(termWidth) - indent - labelWidth - 2
                             : 32;
    const auto lines = wrapText(value, std::max<size_t>(avail, 16));
    for (size_t k = 0; k < lines.size(); ++k) {
        if (k == 0) {
            std::cout << std::string(indent, ' ') << ui::paint(ui::Style::Dim, padRight(label, labelWidth)) << "  "
                      << ui::paint(style, lines[k]) << "\n";
        } else {
            std::cout << std::string(indent + labelWidth + 2, ' ') << ui::paint(style, lines[k]) << "\n";
        }
    }
}

std::string jsonEscape(const std::string& text) {
    const std::string clean = sanitizeString(text);
    std::string out = "\"";
    for (unsigned char c : clean) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
    return out;
}

bool endsWith(const std::string& text, const std::string& suffix) {
    return text.size() >= suffix.size() &&
           text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string joinStrings(const std::vector<std::string>& items, const char* sep = ", ") {
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i) out += sep;
        out += items[i];
    }
    return out;
}

std::string formatRateList(const std::vector<double>& rates) {
    std::vector<std::string> parts;
    parts.reserve(rates.size());
    for (double r : rates) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%g", r);
        parts.push_back(buf);
    }
    return parts.empty() ? "-" : joinStrings(parts, ", ");
}

std::string formatChannelSummary(const MonitorSummary& summary) {
    std::vector<std::string> parts;
    for (const auto& kv : summary.framesPerFreq) {
        const uint32_t freq = kv.first;
        const int ch = channelFromFrequency(freq);
        std::string item = freq > 0 ? (ch > 0 ? "ch " + std::to_string(ch) + " (" + bandLabel(bandFromFrequency(freq)) + ")" : std::to_string(freq) + " MHz") : "unknown";
        item += ": " + std::to_string(kv.second);
        parts.push_back(item);
    }
    return parts.empty() ? "none" : joinStrings(parts, ", ");
}

std::string parseBandArg(const std::string& raw, int& mask) {
    std::string v = toLowerAscii(raw);
    v.erase(std::remove(v.begin(), v.end(), ' '), v.end());
    if (v == "2.4" || v == "2" || v == "2.4ghz" || v == "24") mask = 1;
    else if (v == "5" || v == "5ghz") mask = 2;
    else if (v == "6" || v == "6ghz") mask = 4;
    else if (v == "all") mask = 7;
    else if (v == "2.4+5" || v == "5+2.4" || v == "2+5" || v == "5+2") mask = 3;
    else if (v == "5+6" || v == "6+5") mask = 6;
    else if (v == "2.4+6" || v == "6+2.4" || v == "2+6") mask = 5;
    else if (v == "2.4+5+6" || v == "all") mask = 7;
    else return "invalid --band value \"" + raw + "\" (use 2.4, 5, 6, 2.4+5, 5+6, or all)";
    return "";
}

} // namespace

App::App(AppOptions options) : opts_(std::move(options)) {}
App::~App() = default;

bool App::refreshInterfaces(bool keepSelection) {
    std::string previousId;
    if (keepSelection && selected_ >= 0 && selected_ < static_cast<int>(interfaces_.size())) {
        previousId = interfaces_[static_cast<size_t>(selected_)].id;
    }
    std::string err;
    std::vector<InterfaceInfo> fresh = platform_->interfaces(&err);
    if (fresh.empty()) {
        if (!err.empty()) logLine(ui::paint(ui::Style::Yellow, "Interface enumeration: ") + err);
        interfaces_.clear();
        selected_ = -1;
        return false;
    }
    interfaces_ = std::move(fresh);
    selected_ = -1;
    if (!previousId.empty()) {
        for (size_t i = 0; i < interfaces_.size(); ++i) {
            if (interfaces_[i].id == previousId) {
                selected_ = static_cast<int>(i);
                break;
            }
        }
    }
    if (selected_ < 0) selected_ = chooseDefaultInterface(interfaces_);
    return true;
}

bool App::applyInterfaceOption() {
    if (!opts_.interfaceName.empty()) {
        int found = -1;
        for (size_t i = 0; i < interfaces_.size(); ++i) {
            if (toLowerAscii(interfaces_[i].name) == toLowerAscii(opts_.interfaceName) ||
                toLowerAscii(interfaces_[i].id) == toLowerAscii(opts_.interfaceName)) {
                found = static_cast<int>(i);
                break;
            }
        }
        if (found < 0) {
            long long n = 0;
            if (parseLong(opts_.interfaceName, n) && n >= 1 && n <= static_cast<long long>(interfaces_.size())) {
                found = static_cast<int>(n - 1);
            }
        }
        if (found < 0) {
            logLine(ui::paint(ui::Style::BoldRed, "Interface not found: ") + sanitizeString(opts_.interfaceName));
            return false;
        }
        selected_ = found;
    }
    if (selected_ < 0) selected_ = chooseDefaultInterface(interfaces_);
    if (selected_ < 0) {
        logLine("No wireless interfaces found.");
        return false;
    }
    return true;
}

bool App::setup() {
    platform_ = createPlatform();
    if (!platform_) {
        logLine("This platform is not supported by this build.");
        return false;
    }
    std::string err;
    if (!platform_->available(&err)) {
        logLine(ui::paint(ui::Style::BoldRed, "Wi-Fi backend unavailable: ") + err);
        return false;
    }
    if (!refreshInterfaces(false)) {
        logLine("No wireless interfaces found." +
                std::string(platform_->scanNeedsRoot() ? " Check rfkill, the Wi-Fi driver, and permissions." : ""));
        return false;
    }
    if (!applyInterfaceOption()) return false;
    return true;
}

void App::logLine(const std::string& text) const {
    if (opts_.json) std::cerr << text << "\n";
    else std::cout << text << "\n";
}

void App::outLine(const std::string& text) const { std::cout << text << "\n"; }

void App::printSelectedInterface() const {
    if (selected_ < 0 || selected_ >= static_cast<int>(interfaces_.size())) return;
    const InterfaceInfo& info = interfaces_[static_cast<size_t>(selected_)];
    std::cout << ui::paint(ui::Style::Bold, "Interface " + std::to_string(selected_ + 1) + "/" +
                                                   std::to_string(interfaces_.size()) + ": ")
              << ui::paint(ui::Style::BoldCyan, sanitizeString(info.name)) << " "
              << ui::paint(info.connected ? ui::Style::Green : ui::Style::Dim,
                           "[" + sanitizeString(info.state) + "]")
              << ui::paint(ui::Style::Dim, " · " + sanitizeString(info.mode)) << "\n";
    if (info.connected) {
        std::string line = "  connected to \"" + sanitizeString(info.connectedSsid) + "\"";
        if (!info.connectedBssid.empty()) line += " via " + info.connectedBssid;
        if (info.rxRateMbps > 0.0 || info.txRateMbps > 0.0) {
            char buf[64];
            std::snprintf(buf, sizeof(buf), " · %.1f / %.1f Mbps", info.rxRateMbps, info.txRateMbps);
            line += buf;
        }
        if (info.signalQuality >= 0) line += " · signal " + std::to_string(info.signalQuality) + "%";
        std::cout << ui::paint(ui::Style::Dim, line) << "\n";
    }
    if (info.channel > 0) {
        std::cout << ui::paint(ui::Style::Dim, "  channel " + std::to_string(info.channel)) << "\n";
    }
    if (!info.radioOn) {
        std::cout << ui::paint(ui::Style::Yellow, "  Wi-Fi radio is off") << "\n";
    }
}

void App::printBanner() {
    std::cout << "\n"
              << ui::paint(ui::Style::BoldCyan, "WiFiScope 1.0.0") << ui::paint(ui::Style::Dim, "  ·  ") 
              << ui::paint(ui::Style::Dim, platform_ ? platform_->backendName() : "") << "\n";
    printSelectedInterface();
}

std::vector<BssEntry> App::scanNow(bool announce, int* resultCode) {
    if (resultCode) *resultCode = 1;
    if (selected_ < 0 || selected_ >= static_cast<int>(interfaces_.size())) {
        logLine(ui::paint(ui::Style::BoldRed, "No wireless interface selected."));
        return {};
    }
    const InterfaceInfo iface = interfaces_[static_cast<size_t>(selected_)];
    if (announce) logLine(ui::paint(ui::Style::Dim, "Scanning on " + sanitizeString(iface.name) + " ..."));
    const uint64_t start = steadyMs();
    std::string scanNote;
    const bool scanOk = platform_->triggerScan(iface, &scanNote);
    const double elapsed = static_cast<double>(steadyMs() - start) / 1000.0;
    if (!scanOk && !scanNote.empty()) {
        const bool permission = scanNote.find("root") != std::string::npos ||
                                scanNote.find("Location") != std::string::npos ||
                                scanNote.find("Access") != std::string::npos;
        logLine(ui::paint(ui::Style::Yellow, permission ? "Scan not available: " : "Scan note: ") + scanNote);
    }
    std::string resultErr;
    std::vector<BssEntry> fresh = platform_->scanResults(iface, &resultErr);
    if (!resultErr.empty()) logLine(ui::paint(ui::Style::Yellow, "Results note: ") + resultErr);
    if (!resultErr.empty() && fresh.empty()) {
        if (resultCode) *resultCode = 1;
        return {};
    }
    results_ = std::move(fresh);
    sortBssEntries(results_);
    hasResults_ = true;
    hasMonitor_ = false;
    lastMonitor_ = MonitorSummary{};
    refreshInterfaces(true);
    logLine(ui::paint(ui::Style::Dim, "Scan finished in " + formatDuration(elapsed) + " · " +
                                           std::to_string(results_.size()) + " network" +
                                           (results_.size() == 1 ? "" : "s")));
    if (resultCode) *resultCode = 0;
    return results_;
}

ExportContext App::makeContext() const {
    ExportContext ctx;
    ctx.backend = platform_ ? platform_->backendName() : "";
    if (selected_ >= 0 && selected_ < static_cast<int>(interfaces_.size())) {
        ctx.interfaceName = interfaces_[static_cast<size_t>(selected_)].name;
        ctx.interfaceId = interfaces_[static_cast<size_t>(selected_)].id;
    }
    ctx.generatedAt = isoUtcNow();
    ctx.entries = results_;
    ctx.hasMonitor = hasMonitor_;
    ctx.monitor = lastMonitor_;
    return ctx;
}

void App::printTable() {
    if (results_.empty()) {
        std::cout << ui::paint(ui::Style::Dim, "  (no networks)") << "\n";
        return;
    }
    const int tw = ui::termWidth();
    const bool full = tw >= 113;
    const bool medium = tw >= 92;
    struct Column {
        std::string title;
        size_t width;
        bool right;
    };
    std::vector<Column> cols;
    int fixed = 0; // sum of widths + separators, excluding security
    if (full) {
        cols = {{"#", 3, true}, {"SSID", 24, false}, {"BSSID", 17, false}, {"SIGNAL", 14, false},
                {"BAND", 7, false}, {"CH", 3, true}, {"WIDTH", 7, true}, {"PHY", 9, false}};
    } else if (medium) {
        cols = {{"#", 3, true}, {"SSID", 24, false}, {"BSSID", 17, false}, {"SIGNAL", 14, false},
                {"CH", 3, true}, {"PHY", 9, false}};
    } else {
        cols = {{"#", 3, true}, {"SSID", 20, false}, {"SIGNAL", 14, false}, {"CH", 3, true}, {"PHY", 9, false}};
    }
    for (const Column& c : cols) fixed += static_cast<int>(c.width);
    fixed += static_cast<int>(cols.size()); // separators including the one before security
    size_t secWidth = tw > fixed + 6 ? static_cast<size_t>(tw - fixed) : 10;

    auto renderRow = [&](const std::vector<std::string>& cells, const std::vector<ui::Style>& styles,
                         bool header) {
        for (size_t i = 0; i < cols.size(); ++i) {
            if (i) std::cout << " ";
            const std::string cell = header ? cells[i] : truncateWidth(cells[i], cols[i].width);
            const std::string padded = cols[i].right ? padLeft(cell, cols[i].width) : padRight(cell, cols[i].width);
            const ui::Style st = header ? ui::Style::BoldCyan : styles[i];
            std::cout << ui::paint(st, padded);
        }
        if (!header) {
            std::cout << " ";
            const std::string sec = truncateWidth(cells.back(), secWidth);
            std::cout << ui::paint(styles.back(), padRight(sec, secWidth));
        }
        std::cout << "\n";
    };

    for (size_t i = 0; i < cols.size(); ++i) {
        if (i) std::cout << " ";
        std::cout << ui::paint(ui::Style::BoldCyan,
                               cols[i].right ? padLeft(cols[i].title, cols[i].width)
                                             : padRight(cols[i].title, cols[i].width));
    }
    std::cout << " " << ui::paint(ui::Style::BoldCyan, padRight("SECURITY", secWidth)) << "\n";
    std::cout << ui::paint(ui::Style::Dim, ui::hline(static_cast<size_t>(tw))) << "\n";

    for (size_t i = 0; i < results_.size(); ++i) {
        const BssEntry& b = results_[i];
        std::vector<std::string> cells;
        std::vector<ui::Style> styles;
        cells.push_back(std::to_string(i + 1));
        styles.push_back(ui::Style::Dim);

        const std::string marker = b.connected ? (ui::asciiMode() ? "* " : "● ") : "  ";
        cells.push_back(marker + b.displaySsid());
        styles.push_back(b.connected ? ui::Style::Bold : (isEmptySsid(b.ssid) ? ui::Style::Dim : ui::Style::Reset));

        if (full || medium) {
            cells.push_back(b.hasBssid ? macToString(b.bssid) : "-");
            styles.push_back(b.hasBssid ? ui::Style::Reset : ui::Style::Dim);
        }

        std::string sig;
        if (b.hasRssi) {
            const int pct = b.signalPercent >= 0 ? b.signalPercent : qualityFromRssi(b.rssiDbm);
            sig = std::to_string(b.rssiDbm) + " dBm " + std::to_string(pct) + "%";
        } else if (b.signalPercent >= 0) {
            sig = "? dBm " + std::to_string(b.signalPercent) + "%";
        } else {
            sig = "?";
        }
        cells.push_back(sig);
        ui::Style sigStyle = ui::Style::Dim;
        if (b.hasRssi) {
            sigStyle = b.rssiDbm >= -60 ? ui::Style::Green : (b.rssiDbm >= -75 ? ui::Style::Yellow : ui::Style::Red);
        }
        styles.push_back(sigStyle);

        if (full) {
            cells.push_back(b.band != 0 ? bandLabel(b.band) : "?");
            styles.push_back(ui::Style::Reset);
        }
        cells.push_back(b.channel != 0 ? std::to_string(b.channel) : "-");
        styles.push_back(ui::Style::Reset);
        if (full) {
            cells.push_back(b.widthMhz <= 0 ? "-" : (b.width80p80 ? "80+80" : std::to_string(b.widthMhz)));
            styles.push_back(ui::Style::Reset);
        }
        cells.push_back(b.phy.empty() ? "?" : b.phy);
        styles.push_back(ui::Style::Reset);

        cells.push_back(sanitizeString(entrySecurityLabel(b)));
        styles.push_back(ui::Style::Reset);

        renderRow(cells, styles, false);
    }
    std::cout << "\n"
              << ui::paint(ui::Style::Dim, "  " + std::to_string(results_.size()) + " network" +
                                               (results_.size() == 1 ? "" : "s") +
                                               " · sorted by signal strength · use \"show <#>\" for full details")
              << "\n";
}

void App::printDetail(size_t idx, bool raw) {
    if (idx >= results_.size()) return;
    const BssEntry& b = results_[idx];
    const SecurityInfo& sec = b.dec.sec;
    const int tw = std::max(ui::termWidth(), 40);
    const size_t LW = 20;
    const size_t rectWidth = static_cast<size_t>(tw);

    auto field = [&](const std::string& label, const std::string& value,
                     ui::Style style = ui::Style::Reset) {
        printKeyValue(label, value, LW, style, tw);
    };
    auto section = [&](const std::string& title) {
        const size_t titleW = displayWidth(title);
        const size_t rule = rectWidth > titleW + 2 ? rectWidth - titleW - 1 : 4;
        std::cout << "\n" << ui::paint(ui::Style::BoldCyan, title) << " "
                  << ui::paint(ui::Style::Dim, ui::repeat(ui::box().h, rule)) << "\n";
    };

    std::cout << "\n" << ui::paint(ui::Style::Dim, ui::hline(rectWidth)) << "\n";
    const std::string title = "#" + std::to_string(idx + 1) + "  " + b.displaySsid() + "  " +
                              ui::box().v + "  " + (b.hasBssid ? macToString(b.bssid) : "(no BSSID)") + "  " +
                              ui::box().v + "  " + vendorForMac(b.bssid);
    std::cout << " " << ui::paint(ui::Style::BoldWhite, truncateWidth(title, rectWidth > 2 ? rectWidth - 2 : rectWidth))
              << "\n";
    std::cout << ui::paint(ui::Style::Dim, ui::hline(rectWidth)) << "\n";

    // ------------------------------------------------------------------ identity
    section("IDENTITY & RADIO");
    field("SSID", b.displaySsid() + (b.ssidRevealed ? "  (revealed by passive monitoring)" : ""),
          isEmptySsid(b.ssid) ? ui::Style::Dim : ui::Style::BoldWhite);
    field("BSSID", b.hasBssid ? macToString(b.bssid) : "-");
    if (!b.bssType.empty()) field("BSS type", b.bssType);
    field("PHY", phyFullLabel(b));
    std::string radio = b.band != 0 ? bandLabel(b.band) : "unknown band";
    radio += " · channel " + (b.channel != 0 ? std::to_string(b.channel) : std::string("?"));
    radio += " · " + widthLabel(b);
    if (b.centerFreqMhz != 0) {
        radio += " · center " + std::to_string(b.centerFreqMhz) + " MHz";
        if (b.centerFreqSeg1Mhz != 0) radio += " / " + std::to_string(b.centerFreqSeg1Mhz) + " MHz";
    }
    field("Radio", radio);
    if (b.frequencyMhz != 0) field("Frequency", std::to_string(b.frequencyMhz) + " MHz");
    if (b.beaconInterval != 0) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%u TU (%.1f ms)", static_cast<unsigned>(b.beaconInterval),
                      static_cast<double>(b.beaconInterval) * 1.024);
        field("Beacon interval", buf);
    }
    if (b.tsf != 0) field("TSF", std::to_string(b.tsf));
    std::string seen;
    if (b.hasAge) seen += "OS scan " + formatAgeMs(b.ageMs) + " ago";
    if (b.monitorLastSeenSec >= 0.0) {
        double age = lastMonitor_.elapsedSec - b.monitorLastSeenSec;
        if (age < 0.0) age = 0.0;
        if (!seen.empty()) seen += " · ";
        seen += "monitor frame " + formatDuration(age) + " ago";
    }
    if (!seen.empty()) field("Last seen", seen);
    std::string source = b.fromMonitor && !b.fromScan ? "passive monitor" : (b.fromMonitor ? "active scan + passive monitor" : "active scan");
    if (b.fromMonitor) {
        source += " · beacons " + std::to_string(b.beaconsSeen) + ", probe responses " +
                  std::to_string(b.probeResponsesSeen);
    }
    field("Source", source);
    if (b.availableListed) {
        std::string osLine = b.connectable ? "connectable" : "not connectable";
        if (b.hasProfile) osLine += " · saved profile" + (b.profileName.empty() ? "" : " \"" + sanitizeString(b.profileName) + "\"");
        if (b.connected) osLine += " · currently connected";
        field("OS status", osLine);
    }

    // -------------------------------------------------------------------- signal
    section("SIGNAL");
    {
        std::string sig;
        if (b.hasRssi) sig = std::to_string(b.rssiDbm) + " dBm";
        if (b.signalPercent >= 0) {
            if (!sig.empty()) sig += " · ";
            sig += std::to_string(b.signalPercent) + "%";
        }
        if (b.linkQuality >= 0) {
            if (!sig.empty()) sig += " · ";
            sig += "driver link quality " + std::to_string(b.linkQuality);
        }
        if (sig.empty()) sig = "unknown";
        ui::Style st = ui::Style::Reset;
        if (b.hasRssi) st = b.rssiDbm >= -60 ? ui::Style::Green : (b.rssiDbm >= -75 ? ui::Style::Yellow : ui::Style::Red);
        field("Signal", sig, st);
        if (b.hasMonitorSignal) {
            field("Monitor RSSI", std::to_string(b.monitorSignalMin) + " to " + std::to_string(b.monitorSignalMax) + " dBm");
        }
    }

    // ------------------------------------------------------------------ security
    section("SECURITY");
    {
        const bool privacy = sec.privacyBit || (b.capability & 0x10) != 0 || b.securityEnabledOs;
        const bool decoded = sec.rsn || sec.wpa;
        field("Summary", decoded ? securitySummary(sec, privacy) : entrySecurityLabel(b), ui::Style::BoldWhite);
        field("PMF", sec.rsn ? (sec.mfpr() ? "required" : (sec.mfpc() ? "capable" : "not advertised"))
                            : (b.ieBlob.empty() ? "not available (no IE data)" : "not advertised"));
        auto suiteList = [](const std::vector<uint32_t>& suites, bool akm) {
            std::vector<std::string> out;
            for (uint32_t s : suites) {
                out.push_back(std::string(akm ? akmSuiteName(s) : cipherSuiteName(s)) + " [" + suiteOuiString(s) + "]");
            }
            return out.empty() ? std::string("-") : joinStrings(out, ", ");
        };
        if (sec.rsn) {
            field("RSN group cipher", cipherSuiteName(sec.groupCipher) + " [" + suiteOuiString(sec.groupCipher) + "]");
            field("RSN pairwise", suiteList(sec.pairwiseCiphers, false));
            field("RSN AKM suites", suiteList(sec.akms, true));
            std::vector<std::string> capFlags;
            if (sec.preAuth()) capFlags.push_back("pre-authentication");
            capFlags.push_back("PTKSA replay " + std::to_string(sec.ptksaReplayCounter()));
            capFlags.push_back("GTKSA replay " + std::to_string(sec.gtksaReplayCounter()));
            if (sec.mfpr()) capFlags.push_back("MFP required");
            if (sec.mfpc()) capFlags.push_back("MFP capable");
            if (sec.peerKeyEnabled()) capFlags.push_back("PeerKey enabled");
            if (sec.ocvc()) capFlags.push_back("OCVC");
            field("RSN capabilities", "0x" + hexU8(static_cast<uint8_t>(sec.rsnCapabilities >> 8)) +
                                          hexU8(static_cast<uint8_t>(sec.rsnCapabilities & 0xFF)) + " · " +
                                          joinStrings(capFlags, ", "));
            if (sec.mgmtGroupCipher != 0) {
                field("Mgmt group cipher", cipherSuiteName(sec.mgmtGroupCipher) + " [" +
                                               suiteOuiString(sec.mgmtGroupCipher) + "]");
            }
        }
        if (sec.wpa) {
            field("WPA version", std::to_string(sec.wpaVersion));
            field("WPA group cipher", cipherSuiteName(sec.wpaGroupCipher) + " [" + suiteOuiString(sec.wpaGroupCipher) + "]");
            field("WPA pairwise", suiteList(sec.wpaPairwise, false));
            field("WPA AKM suites", suiteList(sec.wpaAkms, true));
        }
        if (sec.wps) field("WPS", wpsSummary(sec));
        if (sec.wmm) {
            field("WMM", sec.wmmInfo.present ? ("parameter element, QoS info 0x" + hexU8(sec.wmmInfo.qosInfo)) : "vendor element present");
        }
        if (!b.osAuth.empty() || !b.osCipher.empty()) {
            std::string osLine = b.osAuth.empty() ? "-" : b.osAuth;
            if (!b.osCipher.empty()) osLine += " · " + b.osCipher;
            if (b.securityEnabledOs) osLine += " · security enabled";
            field("OS reported", osLine);
        }
    }

    // -------------------------------------------------------------- capabilities
    section("CAPABILITIES");
    field("Capability info", "0x" + hexU8(static_cast<uint8_t>(b.capability >> 8)) +
                                 hexU8(static_cast<uint8_t>(b.capability & 0xFF)) + " · " +
                                 capabilityFlags(b.capability));

    // --------------------------------------------------------------------- rates
    section("RATES");
    if (!b.dec.rates.supported.empty()) {
        field("Supported", formatRateList(b.dec.rates.supported) + " Mbps");
        if (!b.dec.rates.basic.empty()) field("Basic", formatRateList(b.dec.rates.basic) + " Mbps");
        char maxBuf[64];
        std::snprintf(maxBuf, sizeof(maxBuf), "%g Mbps", b.dec.rates.supported.back());
        field("Max supported", maxBuf);
    }
    if (!b.osRateSet.empty()) {
        const OsRateSetView view = interpretOsRateSet(b.osRateSet);
        field("OS driver rate set", formatRateList(view.supported) + " Mbps");
        if (!view.basic.empty()) field("OS basic rates", formatRateList(view.basic) + " Mbps");
    }
    if (b.dec.rates.supported.empty() && b.osRateSet.empty()) field("Rates", "not advertised");

    // ---------------------------------------------------- HT / VHT / HE
    if (b.dec.ht.present || b.dec.htOp.present || b.dec.vht.present || b.dec.vhtOp.present || b.dec.he.present ||
        b.dec.heOp.present || b.dec.he6gOp.present || b.dec.he6gBandCap.present) {
        section("802.11n / ac / ax CAPABILITIES");
        if (b.dec.ht.present) field("HT capabilities", htCapabilitySummary(b.dec.ht));
        if (b.dec.htOp.present) field("HT operation", htOperationSummary(b.dec.htOp));
        if (b.dec.vht.present) field("VHT capabilities", vhtCapabilitySummary(b.dec.vht));
        if (b.dec.vhtOp.present) field("VHT operation", vhtOperationSummary(b.dec.vhtOp));
        if (b.dec.he.present) field("HE capabilities", heCapabilitySummary(b.dec.he));
        if (b.dec.heOp.present || b.dec.he6gOp.present) field("HE operation", heOperationSummary(b.dec.heOp, b.dec.he6gOp));
        if (b.dec.he6gBandCap.present) {
            field("HE 6 GHz band caps", "0x" + hexU8(static_cast<uint8_t>(b.dec.he6gBandCap.raw >> 8)) +
                                            hexU8(static_cast<uint8_t>(b.dec.he6gBandCap.raw & 0xFF)));
        }
    }

    // ------------------------------------------------------------------ bss load
    section("BSS LOAD");
    if (b.dec.load.present) {
        field("Stations", std::to_string(b.dec.load.stationCount));
        {
            const unsigned rawUtil = b.dec.load.channelUtilization;
            const unsigned pct = (rawUtil * 100u + 127u) / 255u;
            field("Channel utilization", std::to_string(rawUtil) + " / 255 (about " + std::to_string(pct) + "%)");
        }
        if (b.dec.load.hasAvailableCapacity) {
            field("Available capacity", std::to_string(b.dec.load.availableCapacity) + " (of 65536)");
        } else {
            field("Available capacity", "not available (no BSS Load element; value from OS cache)");
        }
    } else {
        field("Advertised", "no BSS Load element");
    }

    // ------------------------------------------------------------------- country
    if (b.dec.country.present) {
        section("COUNTRY");
        field("Country code", b.dec.country.code);
        const char env = b.dec.country.environment;
        field("Environment", env == 'I' ? "indoor" : env == 'O' ? "outdoor" : env == ' ' ? "indoor/outdoor" : std::string(1, env));
        std::vector<std::string> chans;
        for (const auto& c : b.dec.country.channels) {
            std::string item;
            if (c.channelCount <= 1) {
                item = std::to_string(c.firstChannel);
            } else if (c.firstChannel >= 1 && c.firstChannel + c.channelCount - 1 <= 14) {
                item = std::to_string(c.firstChannel) + "-" + std::to_string(c.firstChannel + c.channelCount - 1);
            } else {
                item = "start " + std::to_string(c.firstChannel) + ", " + std::to_string(c.channelCount) + " channels";
            }
            item += " @ " + std::to_string(static_cast<unsigned>(c.maxPower)) + " dBm";
            chans.push_back(item);
        }
        if (!chans.empty()) field("Channels", joinStrings(chans, ", "));
    }

    // ----------------------------------------------------- additional elements
    {
        std::vector<std::pair<std::string, std::string>> extra;
        if (b.dec.hasExtendedCaps) {
            extra.emplace_back("Extended caps", std::to_string(b.dec.extendedCaps.size()) + " bytes: " + hexBytes(b.dec.extendedCaps));
        }
        if (b.dec.hasRmEnabledCaps) {
            extra.emplace_back("RM enabled caps", std::to_string(b.dec.rmEnabledCaps.size()) + " bytes: " + hexBytes(b.dec.rmEnabledCaps));
        }
        if (b.dec.hasRsnx) extra.emplace_back("RSNXE", std::to_string(b.dec.rsnx.size()) + " bytes: " + hexBytes(b.dec.rsnx));
        if (b.dec.hasMobilityDomain) {
            extra.emplace_back("Mobility domain", "MDID " + hexU8(b.dec.mobilityDomain[0]) + ":" +
                                                       hexU8(b.dec.mobilityDomain[1]) + ":" + hexU8(b.dec.mobilityDomain[2]));
        }
        if (b.dec.hasSupportedOperatingClasses) {
            extra.emplace_back("Operating classes", hexBytes(b.dec.supportedOperatingClasses));
        }
        if (b.dec.hasRoamingConsortium) extra.emplace_back("Roaming consortium", hexBytes(b.dec.roamingConsortium));
        if (b.dec.erp.present) {
            std::vector<std::string> flags;
            if (b.dec.erp.value & 0x01) flags.push_back("non-ERP present");
            if (b.dec.erp.value & 0x02) flags.push_back("use protection");
            if (b.dec.erp.value & 0x04) flags.push_back("Barker preamble");
            extra.emplace_back("ERP", flags.empty() ? "no flags" : joinStrings(flags));
        }
        if (b.dec.hasPowerConstraint) extra.emplace_back("Power constraint", std::to_string(static_cast<unsigned>(b.dec.powerConstraint)) + " dB");
        if (b.dec.interworking.present) {
            for (const IeElement& el : b.ies) {
                if (el.id == 107) {
                    extra.emplace_back("Interworking", ieSummary(el));
                    break;
                }
            }
        }
        if (!extra.empty()) {
            section("ADDITIONAL ELEMENTS");
            for (const auto& kv : extra) field(kv.first, kv.second);
        }
    }

    // -------------------------------------------------------- passive monitor
    if (b.fromMonitor || !b.clients.empty()) {
        section("PASSIVE OBSERVATIONS");
        if (b.fromMonitor) {
            field("Monitor frames", "beacons " + std::to_string(b.beaconsSeen) + " · probe responses " +
                                         std::to_string(b.probeResponsesSeen));
            if (b.hasMonitorSignal) {
                field("Monitor RSSI", std::to_string(b.monitorSignalMin) + " to " + std::to_string(b.monitorSignalMax) + " dBm");
            }
        }
        if (b.clients.empty()) {
            field("Clients", "no data-frame clients observed");
        } else {
            for (const ClientObservation& c : b.clients) {
                std::string line = macToString(c.mac);
                const std::string vendor = vendorForMac(c.mac);
                if (!vendor.empty()) line += " (" + vendor + ")";
                line += " · " + std::to_string(c.frames) + " data frame" + (c.frames == 1 ? "" : "s");
                if (hasMonitor_ && lastMonitor_.elapsedSec >= c.lastSeenSec) {
                    line += " · last seen " + formatDuration(lastMonitor_.elapsedSec - c.lastSeenSec) + " ago";
                }
                field("Client", line);
            }
        }
    }

    // -------------------------------------------------------------------- IEs
    section("INFORMATION ELEMENTS (" + std::to_string(b.ies.size()) + ")");
    if (raw && !b.ieBlob.empty()) field("Raw IE blob", hexBytes(b.ieBlob));
    if (b.ieDecodeFailed) field("Decode warning", b.ieDecodeError, ui::Style::Yellow);
    if (b.ies.empty()) {
        std::cout << ui::paint(ui::Style::Dim, "  No IE data was provided by the OS/driver for this BSS.") << "\n";
    } else {
        const size_t wId = 3, wExt = 3, wLen = 4;
        const size_t wName = tw > 70 ? 26 : (tw > 52 ? 16 : 10);
        const size_t prefix = 2 + wId + 2 + wExt + 2 + wLen + 2 + wName + 2;
        const size_t summaryW = tw > static_cast<int>(prefix) + 8 ? static_cast<size_t>(tw) - prefix : 20;
        std::cout << "  " << ui::paint(ui::Style::BoldCyan, padLeft("ID", wId)) << "  "
                  << ui::paint(ui::Style::BoldCyan, padLeft("Ext", wExt)) << "  "
                  << ui::paint(ui::Style::BoldCyan, padLeft("Len", wLen)) << "  "
                  << ui::paint(ui::Style::BoldCyan, padRight("Name", wName)) << "  "
                  << ui::paint(ui::Style::BoldCyan, "Summary") << "\n";
        std::cout << ui::paint(ui::Style::Dim, ui::hline(rectWidth)) << "\n";
        for (const IeElement& el : b.ies) {
            std::string name = ieName(el);
            std::string summary = sanitizeString(ieSummary(el));
            std::vector<std::string> lines = wrapText(summary, summaryW);
            std::cout << "  " << padLeft(std::to_string(el.id), wId) << "  "
                      << padLeft(el.hasExt ? std::to_string(el.extId) : std::string("-"), wExt) << "  "
                      << padLeft(std::to_string(el.body.size()), wLen) << "  "
                      << padRight(truncateWidth(name, wName), wName) << "  " << lines.front() << "\n";
            for (size_t k = 1; k < lines.size(); ++k) {
                std::cout << std::string(prefix, ' ') << lines[k] << "\n";
            }
            if (raw) {
                std::vector<std::string> hexLines = wrapText("hex: " + hexBytes(el.body), summaryW > 20 ? summaryW : 20);
                for (const std::string& h : hexLines) std::cout << std::string(prefix, ' ') << ui::paint(ui::Style::Dim, h) << "\n";
            }
        }
        if (!raw) {
            std::cout << ui::paint(ui::Style::Dim, "  Use \"show " + std::to_string(idx + 1) +
                                                        " --raw\" to dump the full hexadecimal IE blob.") << "\n";
        }
    }
    std::cout << "\n" << ui::paint(ui::Style::Dim, ui::hline(rectWidth)) << "\n";
}

void App::printMonitorSummary(const MonitorSummary& summary) const {
    const int tw = std::max(ui::termWidth(), 40);
    const size_t LW = 22;
    std::cout << "\n" << ui::paint(ui::Style::BoldCyan, "MONITOR SUMMARY") << " "
              << ui::paint(ui::Style::Dim, ui::repeat(ui::box().h, static_cast<size_t>(std::max(tw - 16, 4)))) << "\n";
    auto field = [&](const std::string& label, const std::string& value, ui::Style style = ui::Style::Reset) {
        printKeyValue(label, value, LW, style, tw);
    };
    field("Duration", formatDuration(summary.elapsedSec));
    field("Frames", std::to_string(summary.totalFrames) + " total · " + std::to_string(summary.beacons) + " beacons · " +
                        std::to_string(summary.probeRequests) + " probe requests · " +
                        std::to_string(summary.probeResponses) + " probe responses · " +
                        std::to_string(summary.dataFrames) + " data · " +
                        std::to_string(summary.controlFrames) + " control · " +
                        std::to_string(summary.otherFrames) + " other");
    field("Errors", std::to_string(summary.malformed) + " malformed · " + std::to_string(summary.badFcs) + " bad FCS dropped");
    if (!summary.framesPerFreq.empty()) field("Channels heard", formatChannelSummary(summary));
    if (!summary.probedSsidCounts.empty()) {
        std::vector<std::string> parts;
        const size_t limit = 15;
        for (size_t i = 0; i < summary.probedSsidCounts.size() && i < limit; ++i) {
            parts.push_back("\"" + summary.probedSsidCounts[i].first + "\" x" + std::to_string(summary.probedSsidCounts[i].second));
        }
        std::string text = joinStrings(parts, ", ");
        if (summary.probedSsidCounts.size() > limit) {
            text += " ... +" + std::to_string(summary.probedSsidCounts.size() - limit) + " more";
        }
        field("Probed SSIDs", text);
    } else {
        field("Probed SSIDs", "none captured");
    }
    if (!summary.probers.empty()) {
        std::vector<std::string> parts;
        const size_t limit = 10;
        for (size_t i = 0; i < summary.probers.size() && i < limit; ++i) {
            parts.push_back(macToString(summary.probers[i].mac) + " -> \"" + summary.probers[i].ssid + "\" x" +
                            std::to_string(summary.probers[i].count));
        }
        std::string text = joinStrings(parts, " · ");
        if (summary.probers.size() > limit) text += " ... +" + std::to_string(summary.probers.size() - limit) + " more";
        field("Probing clients", text);
    }
    std::vector<std::string> revealed;
    for (const BssEntry& b : results_) {
        if (b.ssidRevealed) revealed.push_back("\"" + b.displaySsid() + "\" (" + macToString(b.bssid) + ")");
    }
    field("Hidden SSIDs found", revealed.empty() ? "none" : joinStrings(revealed, ", "));
    std::vector<std::string> clientObs;
    size_t clientCount = 0;
    size_t bssWithClients = 0;
    for (const BssEntry& b : results_) {
        if (!b.clients.empty()) {
            ++bssWithClients;
            for (const ClientObservation& c : b.clients) {
                ++clientCount;
                if (clientObs.size() < 10) {
                    clientObs.push_back(macToString(c.mac) + " on " + macToString(b.bssid) + " (" +
                                        std::to_string(c.frames) + "f)");
                }
            }
        }
    }
    if (clientCount == 0) {
        field("Clients observed", "none (no data frames matched a known BSS)");
    } else {
        std::string text = std::to_string(clientCount) + " observation" + (clientCount == 1 ? "" : "s") + " on " +
                           std::to_string(bssWithClients) + " BSSID" + (bssWithClients == 1 ? "" : "s") + ": " +
                           joinStrings(clientObs, " · ");
        if (clientCount > clientObs.size()) text += " ... +" + std::to_string(clientCount - clientObs.size()) + " more";
        field("Clients observed", text);
    }
    size_t monitorOnly = 0;
    for (const BssEntry& b : results_) {
        if (b.fromMonitor && !b.fromScan) ++monitorOnly;
    }
    field("Monitor-only BSSes", std::to_string(monitorOnly) + " (networks not present in the last active scan)");
}

void App::printInterfaces() {
    std::cout << "\n" << ui::paint(ui::Style::BoldCyan, "WIRELESS INTERFACES") << " "
              << ui::paint(ui::Style::Dim, ui::repeat(ui::box().h, 40)) << "\n";
    const int tw = std::max(ui::termWidth(), 40);
    for (size_t i = 0; i < interfaces_.size(); ++i) {
        const InterfaceInfo& info = interfaces_[i];
        const bool sel = static_cast<int>(i) == selected_;
        std::cout << (sel ? ui::paint(ui::Style::BoldGreen, "> ") : "  ") << "[" << (i + 1) << "] "
                  << ui::paint(sel ? ui::Style::BoldWhite : ui::Style::Bold, sanitizeString(info.name)) << " " << ui::paint(
                         ui::Style::Dim, "· " + sanitizeString(info.mode) + " · " + sanitizeString(info.state)) << "\n";
        auto line = [&](const std::string& label, const std::string& value) {
            if (value.empty()) return;
            const auto wrapped = wrapText(sanitizeString(value), static_cast<size_t>(std::max(tw - 28, 24)));
            for (size_t k = 0; k < wrapped.size(); ++k) {
                if (k == 0) std::cout << "      " << ui::paint(ui::Style::Dim, padRight(label, 14)) << " " << wrapped[k] << "\n";
                else std::cout << std::string(21, ' ') << wrapped[k] << "\n";
            }
        };
        line("description", info.description.empty() ? info.name : info.description);
        line("hardware", (info.mac.empty() ? "" : "MAC " + info.mac + " · ") + info.address);
        if (info.connected) {
            std::string conn = "connected to \"" + info.connectedSsid + "\"";
            if (!info.connectedBssid.empty()) conn += " via " + info.connectedBssid;
            if (info.rxRateMbps > 0.0 || info.txRateMbps > 0.0) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), " · %.1f / %.1f Mbps", info.rxRateMbps, info.txRateMbps);
                conn += buf;
            }
            if (info.signalQuality >= 0) conn += " · signal " + std::to_string(info.signalQuality) + "%";
            if (info.channel > 0) conn += " · channel " + std::to_string(info.channel);
            line("connection", conn);
        } else {
            line("state", info.radioOn ? "not connected" : "radio off");
        }
        if (!info.phySummary.empty()) line("supported PHY", info.phySummary);
    }
    std::cout << ui::paint(ui::Style::Dim, "  Use \"interface <n|name>\" to select one.") << "\n";
}

int App::cmdInterfaces() {
    refreshInterfaces(true);
    if (opts_.json) {
        std::ostringstream o;
        o << "{\"interfaces\":[";
        for (size_t i = 0; i < interfaces_.size(); ++i) {
            const InterfaceInfo& info = interfaces_[i];
            if (i) o << ",";
            o << "{\"index\":" << (i + 1) << ",\"name\":" << jsonEscape(info.name)
              << ",\"id\":" << jsonEscape(info.id) << ",\"description\":" << jsonEscape(info.description)
              << ",\"state\":" << jsonEscape(info.state) << ",\"mode\":" << jsonEscape(info.mode)
              << ",\"mac\":" << jsonEscape(info.mac) << ",\"connected\":" << (info.connected ? "true" : "false")
              << ",\"ssid\":" << jsonEscape(info.connectedSsid) << ",\"bssid\":" << jsonEscape(info.connectedBssid)
              << ",\"channel\":" << info.channel << ",\"freq_mhz\":" << info.freqMhz
              << ",\"rx_mbps\":" << info.rxRateMbps << ",\"tx_mbps\":" << info.txRateMbps
              << ",\"signal_percent\":" << info.signalQuality << ",\"radio_on\":" << (info.radioOn ? "true" : "false")
              << ",\"phy_supported\":" << jsonEscape(info.phySummary) << ",\"address\":" << jsonEscape(info.address) << "}";
        }
        o << "],\"selected\":" << (selected_ + 1) << "}\n";
        outLine(o.str());
        return 0;
    }
    printInterfaces();
    return 0;
}

int App::cmdInterface(const std::vector<std::string>& args) {
    if (args.size() < 2) {
        logLine("Usage: interface <n|name>");
        return 2;
    }
    refreshInterfaces(true);
    const std::string wanted = args[1];
    int found = -1;
    long long num = 0;
    if (parseLong(wanted, num) && num >= 1 && num <= static_cast<long long>(interfaces_.size())) {
        found = static_cast<int>(num - 1);
    } else {
        for (size_t i = 0; i < interfaces_.size(); ++i) {
            if (toLowerAscii(interfaces_[i].name) == toLowerAscii(wanted) ||
                toLowerAscii(interfaces_[i].id) == toLowerAscii(wanted)) {
                found = static_cast<int>(i);
                break;
            }
        }
    }
    if (found < 0) {
        logLine(ui::paint(ui::Style::BoldRed, "No such interface: ") + sanitizeString(wanted));
        logLine("Run \"interfaces\" to list the available interfaces.");
        return 1;
    }
    if (found != selected_) {
        selected_ = found;
        results_.clear();
        hasResults_ = false;
        hasMonitor_ = false;
        lastMonitor_ = MonitorSummary{};
    }
    std::cout << ui::paint(ui::Style::BoldCyan, "Selected interface #" + std::to_string(selected_ + 1)) << "\n";
    printSelectedInterface();
    if (!hasResults_) std::cout << ui::paint(ui::Style::Dim, "Run \"scan\" to scan this interface.") << "\n";
    return 0;
}

int App::cmdScan() {
    int code = 0;
    scanNow(true, &code);
    if (hasResults_) {
        if (opts_.json) outLine(buildJson(makeContext()));
        else printTable();
    }
    return code;
}

int App::cmdList() {
    if (!hasResults_) {
        logLine(ui::paint(ui::Style::Yellow, "No scan results yet. Run \"scan\" first."));
        return 1;
    }
    if (opts_.json) outLine(buildJson(makeContext()));
    else printTable();
    return 0;
}

int App::cmdShow(const std::vector<std::string>& args) {
    if (args.size() < 2) {
        logLine("Usage: show <n> [--raw]");
        return 2;
    }
    long long n = 0;
    if (!parseLong(args[1], n) || n < 1) {
        logLine("Usage: show <n> [--raw]");
        return 2;
    }
    bool raw = false;
    for (size_t i = 2; i < args.size(); ++i) {
        if (args[i] == "--raw") raw = true;
        else {
            logLine("Unknown show option: " + sanitizeString(args[i]));
            return 2;
        }
    }
    if (!hasResults_) {
        logLine(ui::paint(ui::Style::Yellow, "No scan results yet. Run \"scan\" first."));
        return 1;
    }
    if (static_cast<size_t>(n) > results_.size()) {
        logLine("Index out of range (1-" + std::to_string(results_.size()) + ").");
        return 1;
    }
    if (opts_.json) {
        ExportContext ctx = makeContext();
        ctx.entries.clear();
        ctx.entries.push_back(results_[static_cast<size_t>(n - 1)]);
        ctx.hasMonitor = false;
        outLine(buildJson(ctx));
    } else {
        printDetail(static_cast<size_t>(n - 1), raw);
    }
    return 0;
}

int App::cmdExport(const std::vector<std::string>& args) {
    if (args.size() < 2) {
        logLine("Usage: export <file.json|file.csv>");
        return 2;
    }
    if (!hasResults_) {
        logLine(ui::paint(ui::Style::Yellow, "No scan results to export. Run \"scan\" first."));
        return 1;
    }
    const std::string path = args[1];
    const std::string content = endsWith(toLowerAscii(path), ".csv") ? buildCsv(makeContext()) : buildJson(makeContext());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        logLine(ui::paint(ui::Style::BoldRed, "Could not open file for writing: ") + sanitizeString(path));
        return 1;
    }
    out << content;
    out.close();
    if (!out) {
        logLine(ui::paint(ui::Style::BoldRed, "Failed while writing: ") + sanitizeString(path));
        return 1;
    }
    logLine(ui::paint(ui::Style::Green, "Exported " + std::to_string(results_.size()) + " network" +
                                            (results_.size() == 1 ? "" : "s") + " to " + sanitizeString(path)));
    return 0;
}

int App::cmdMonitor(const std::vector<std::string>& args) {
    double duration = 30.0;
    int channel = 0;
    uint32_t freq = 0;
    bool hopFlag = false;
    int bandMask = 7;
    std::string device;
    for (size_t i = 1; i < args.size(); ++i) {
        const std::string& a = args[i];
        auto take = [&](std::string& value) -> bool {
            if (i + 1 >= args.size()) {
                logLine("Missing value for " + a);
                return false;
            }
            value = args[++i];
            return true;
        };
        if (a == "-t" || a == "--time") {
            std::string v;
            if (!take(v)) return 2;
            if (!parseDoubleStrict(v, duration) || duration < 0.0) {
                logLine("Invalid --time value: " + sanitizeString(v));
                return 2;
            }
        } else if (a == "-c" || a == "--channel") {
            std::string v;
            if (!take(v)) return 2;
            long long n = 0;
            if (!parseLong(v, n) || n < 1 || n > 233) {
                logLine("Invalid --channel value: " + sanitizeString(v) + " (expected 1-233)");
                return 2;
            }
            channel = static_cast<int>(n);
        } else if (a == "--freq") {
            std::string v;
            if (!take(v)) return 2;
            long long n = 0;
            if (!parseLong(v, n) || n < 2300 || n > 7200) {
                logLine("Invalid --freq value: " + sanitizeString(v) + " (expected MHz between 2300 and 7200)");
                return 2;
            }
            freq = static_cast<uint32_t>(n);
        } else if (a == "--hop") {
            hopFlag = true;
        } else if (a == "--band") {
            std::string v;
            if (!take(v)) return 2;
            const std::string err = parseBandArg(v, bandMask);
            if (!err.empty()) {
                logLine(err);
                return 2;
            }
        } else if (a == "--device") {
            if (!take(device)) return 2;
        } else {
            logLine("Unknown monitor option: " + sanitizeString(a));
            return 2;
        }
    }
    if (channel != 0 && freq != 0) {
        logLine("Use either --channel or --freq, not both.");
        return 2;
    }
    if (hopFlag && (channel != 0 || freq != 0)) {
        logLine("--hop cannot be combined with --channel/--freq.");
        return 2;
    }
    const bool hop = channel == 0 && freq == 0;
    if (selected_ < 0 || selected_ >= static_cast<int>(interfaces_.size())) {
        logLine(ui::paint(ui::Style::BoldRed, "No wireless interface selected."));
        return 1;
    }
    std::string reason;
    if (!platform_->monitorAvailable(&reason)) {
        logLine(ui::paint(ui::Style::BoldYellow, "Monitor mode unavailable: ") + reason);
        return 1;
    }
    const InterfaceInfo iface = interfaces_[static_cast<size_t>(selected_)];
    logLine(ui::paint(ui::Style::Dim, "Starting passive monitor on \"" + sanitizeString(iface.name) +
                                           "\" — no frame injection, no decryption."));
    MonitorEngine engine;
    engine.seed(results_);
    engine.setEventCallback([this](const std::string& ev) {
        ui::Style st = ui::Style::Reset;
        if (ev.rfind("NEW BSS", 0) == 0 || ev.rfind("SSID REVEALED", 0) == 0) st = ui::Style::Green;
        else if (ev.rfind("CLIENT", 0) == 0) st = ui::Style::Yellow;
        else if (ev.rfind("PROBE REQUEST", 0) == 0) st = ui::Style::Cyan;
        else if (ev.rfind("HEARD", 0) == 0) st = ui::Style::Dim;
        if (opts_.json) std::cerr << ui::paint(st, "  " + ev) << "\n";
        else std::cout << ui::paint(st, "  " + ev) << "\n";
    });
    MonitorOptions mo;
    mo.durationSec = duration;
    mo.channel = channel;
    mo.freqMhz = freq;
    mo.hop = hop;
    mo.bandMask = bandMask;
    mo.device = device;
    mo.stopRequested = []() { return g_stopRequested.load(); };
    mo.log = [this](const std::string& msg) { logLine(ui::paint(ui::Style::Dim, msg)); };
    std::string err;
    bool ok = false;
    {
        InterruptScope scope;
        ok = platform_->runMonitor(iface, mo, engine, &err);
    }
    if (!ok) {
        logLine(ui::paint(ui::Style::BoldRed, "Monitor failed: ") + err);
        return 1;
    }
    const MonitorSummary summary = engine.summary();
    results_ = engine.entries();
    sortBssEntries(results_);
    hasResults_ = true;
    hasMonitor_ = true;
    lastMonitor_ = summary;
    logLine(ui::paint(ui::Style::Green, "Monitor finished: " + formatDuration(summary.elapsedSec) + " · " +
                                            std::to_string(summary.totalFrames) + " frames captured"));
    if (opts_.json) {
        outLine(buildJson(makeContext()));
    } else {
        printMonitorSummary(summary);
        printTable();
    }
    return 0;
}

int App::cmdWatch(const std::vector<std::string>& args) {
    double interval = 5.0;
    for (size_t i = 1; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (i == 1 && parseDoubleStrict(a, interval)) continue;
        logLine("Usage: watch [seconds]");
        return 2;
    }
    if (interval < 1.0) {
        logLine("watch interval must be at least 1 second.");
        return 2;
    }
    if (platform_->scanNeedsRoot() && !platform_->isElevated()) {
        logLine(ui::paint(ui::Style::Yellow, "watch performs repeated active scans, which require root on this platform."));
        return 1;
    }
    if (selected_ < 0 || selected_ >= static_cast<int>(interfaces_.size())) {
        logLine(ui::paint(ui::Style::BoldRed, "No wireless interface selected."));
        return 1;
    }
    const InterfaceInfo iface = interfaces_[static_cast<size_t>(selected_)];
    InterruptScope scope;
    while (!g_stopRequested.load()) {
        std::string scanNote;
        const bool scanOk = platform_->triggerScan(iface, &scanNote);
        std::string resultErr;
        std::vector<BssEntry> fresh = platform_->scanResults(iface, &resultErr);
        if (resultErr.empty() || !fresh.empty()) {
            results_ = std::move(fresh);
            sortBssEntries(results_);
            hasResults_ = true;
            hasMonitor_ = false;
            lastMonitor_ = MonitorSummary{};
            refreshInterfaces(true);
        }
        ui::clearScreen();
        std::cout << ui::paint(ui::Style::BoldCyan, "WiFiScope live") << ui::paint(ui::Style::Dim, "  ·  " + isoUtcNow()) << "\n";
        printSelectedInterface();
        if (!resultErr.empty()) std::cout << ui::paint(ui::Style::Yellow, "  scan note: " + resultErr) << "\n";
        else if (!scanOk && !scanNote.empty()) std::cout << ui::paint(ui::Style::Yellow, "  scan note: " + scanNote) << "\n";
        printTable();
        std::cout << ui::paint(ui::Style::Dim, "Refreshing every " + formatDuration(interval) + " · press Ctrl+C to stop") << "\n";
        const uint64_t wake = steadyMs() + static_cast<uint64_t>(interval * 1000.0);
        while (!g_stopRequested.load() && steadyMs() < wake) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
    return 0;
}

int App::cmdHelp() {
    std::cout << "\n" << ui::paint(ui::Style::BoldCyan, "Usage") << "\n"
              << "  wifiscope [global options] [command [arguments]]\n"
              << "  With no command an interactive shell starts (auto-scans when stdin is a terminal).\n\n"
              << ui::paint(ui::Style::BoldCyan, "Global options") << "\n"
              << "  -i, --interface <n|name>   Select a wireless interface (1-based index or name)\n"
              << "      --json                 JSON on stdout (status messages go to stderr)\n"
              << "      --no-color             Disable ANSI colors\n"
              << "      --color                Force ANSI colors even when stdout is not a terminal\n"
              << "      --ascii                ASCII borders instead of Unicode box drawing\n"
              << "  -h, --help                 Show this help\n"
              << "  -v, --version              Show the version\n\n"
              << ui::paint(ui::Style::BoldCyan, "Commands") << "\n"
              << "  scan                       Trigger a fresh scan and show the network table\n"
              << "  list                       Show the current cached results\n"
              << "  show <n> [--raw]           Full details for network n (--raw dumps every IE byte)\n"
              << "  interfaces                 List wireless interfaces\n"
              << "  interface <n|name>         Select the interface for subsequent commands\n"
              << "  monitor [options]          Passive monitor-mode capture (no injection)\n"
              << "  watch [seconds]            Clear the screen and rescan periodically (default 5 s)\n"
              << "  export <file>              Export results: .json (everything) or .csv (summary)\n"
              << "  clear                      Clear the screen\n"
              << "  help, quit, exit\n\n"
              << ui::paint(ui::Style::BoldCyan, "Monitor options") << "\n"
              << "  -t, --time <seconds>       Capture duration (default 30; 0 = until Ctrl+C)\n"
              << "  -c, --channel <n>          Lock to one channel (use --band to disambiguate 2.4/5/6 GHz)\n"
              << "      --freq <MHz>           Lock to one frequency in MHz\n"
              << "      --hop                  Hop channels (default when no channel/freq is given)\n"
              << "      --band <2.4|5|6|all>   Bands for hopping (default: all)\n"
              << "      --device <name>        Windows/Npcap capture device (rarely needed)\n\n"
              << ui::paint(ui::Style::BoldCyan, "Notes") << "\n"
              << "  * Linux: active scans and monitor mode require root (CAP_NET_ADMIN).\n"
              << "    Monitor mode uses nl80211 + AF_PACKET directly and restores the interface afterwards.\n"
              << "  * Windows: scans use the Native Wifi API. Windows 11 24H2 gates that API behind\n"
              << "    the Location service; if Windows denies access WiFiScope falls back to\n"
              << "    'netsh wlan' data (basic fields, no raw IEs). Set WIFISCOPE_FORCE_NETSH=1 to\n"
              << "    force the fallback. Monitor mode is optional and uses Npcap (installed with\n"
              << "    raw 802.11 support); it captures the current monitor channel.\n"
              << "    Use Npcap's WlanHelper.exe to change channels on Windows.\n"
              << "  * Monitor mode is passive: it never injects frames, cracks keys or decrypts traffic.\n"
              << "  * 'show' and 'export' work on the results of the current session.\n\n"
              << ui::paint(ui::Style::BoldCyan, "Examples") << "\n"
              << "  wifiscope scan\n"
              << "  wifiscope --json scan > survey.json\n"
              << "  wifiscope --interface 1 scan\n"
              << "  wifiscope monitor --time 60 --band 5\n"
              << "  wifiscope --help\n\n"
              << ui::paint(ui::Style::Dim, "Interactive session:") << "\n"
              << "  wifiscope\n"
              << "  wifiscope> scan\n"
              << "  wifiscope> show 3 --raw\n"
              << "  wifiscope> monitor --time 30\n"
              << "  wifiscope> export survey.json\n";
    return 0;
}

int App::dispatch(const std::vector<std::string>& args) {
    if (args.empty()) return 0;
    const std::string cmd = toLowerAscii(args[0]);
    if (cmd == "help" || cmd == "?") return cmdHelp();
    if (cmd == "interfaces") return cmdInterfaces();
    if (cmd == "interface") return cmdInterface(args);
    if (cmd == "scan") return cmdScan();
    if (cmd == "list" || cmd == "ls") return cmdList();
    if (cmd == "show" || cmd == "info") return cmdShow(args);
    if (cmd == "monitor" || cmd == "mon") return cmdMonitor(args);
    if (cmd == "watch") return cmdWatch(args);
    if (cmd == "export") return cmdExport(args);
    if (cmd == "clear") {
        ui::clearScreen();
        return 0;
    }
    if (cmd == "version") {
        logLine("WiFiScope 1.0.0");
        return 0;
    }
    logLine(ui::paint(ui::Style::Yellow, "Unknown command \"" + sanitizeString(args[0]) + "\". Type \"help\" for commands."));
    return 2;
}

int App::run(const std::vector<std::string>& args) {
    ui::init(opts_.color, opts_.ascii);
    [[maybe_unused]] ConsoleCtrlGuard ctrlGuard;
    if (!args.empty() && (toLowerAscii(args[0]) == "help" || args[0] == "?")) {
        return cmdHelp();
    }
    if (!setup()) return 1;
    if (!args.empty()) {
        return dispatch(args);
    }

    printBanner();
    if (ui::stdinIsTty()) {
        int code = 0;
        scanNow(true, &code);
        if (hasResults_) printTable();
    }
    std::cout << ui::paint(ui::Style::Dim, "Type \"help\" for commands.") << "\n\n";
    while (true) {
        if (ui::stdinIsTty()) {
            std::cout << ui::paint(ui::Style::BoldGreen, "wifiscope> ");
            std::cout.flush();
        }
        std::string line;
        if (!std::getline(std::cin, line)) {
            if (ui::stdinIsTty()) std::cout << "\n";
            break;
        }
        std::vector<std::string> tokens = splitArgs(line);
        if (tokens.empty()) continue;
        const std::string cmd = toLowerAscii(tokens[0]);
        if (cmd == "quit" || cmd == "exit") break;
        dispatch(tokens);
        if (!ui::stdinIsTty()) std::cout << "\n";
    }
    if (ui::stdinIsTty()) std::cout << ui::paint(ui::Style::Dim, "Goodbye.") << "\n";
    return 0;
}

} // namespace wifi

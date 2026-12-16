#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "model.h"

namespace wifi {

struct ProbeObservation {
    Mac mac{};
    std::string ssid; // sanitized display form
    uint64_t count = 0;
    double lastSeenSec = 0.0;
};

struct MonitorSummary {
    double elapsedSec = 0.0;
    uint64_t totalFrames = 0;
    uint64_t beacons = 0;
    uint64_t probeRequests = 0;
    uint64_t probeResponses = 0;
    uint64_t dataFrames = 0;
    uint64_t controlFrames = 0;
    uint64_t otherFrames = 0;
    uint64_t malformed = 0;
    uint64_t badFcs = 0;
    std::map<uint32_t, uint64_t> framesPerFreq;
    std::vector<ProbeObservation> probers;
    std::vector<std::pair<std::string, uint64_t>> probedSsidCounts;
};

// OS-independent passive monitor engine. Platform capture loops feed it raw
// 802.11 frames (radiotap stripped or via feedRadiotap), and it merges every
// beacon / probe response / probe request / data frame into BSS entries.
class MonitorEngine {
public:
    using EventCallback = std::function<void(const std::string&)>;

    MonitorEngine();
    ~MonitorEngine();
    MonitorEngine(const MonitorEngine&) = delete;
    MonitorEngine& operator=(const MonitorEngine&) = delete;
    MonitorEngine(MonitorEngine&&) noexcept;
    MonitorEngine& operator=(MonitorEngine&&) noexcept;

    void setEventCallback(EventCallback callback);
    void seed(const std::vector<BssEntry>& entries);
    void feedRadiotap(const uint8_t* data, size_t len, uint32_t fallbackFreqMhz = 0, int fallbackSignalDbm = 0,
                      bool hasFallbackSignal = false);
    void feedFrame(const uint8_t* data, size_t len, int signalDbm, bool hasSignal, uint32_t freqMhz,
                   bool fcsAtEnd = false);

    std::vector<BssEntry> entries() const;
    MonitorSummary summary() const;
    double elapsedSec() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace wifi

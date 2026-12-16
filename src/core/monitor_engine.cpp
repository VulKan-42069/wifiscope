#include "monitor_engine.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>

#include "frames.h"
#include "ie_parser.h"

namespace wifi {

namespace {

std::string joinList(const std::vector<std::string>& items, const char* sep) {
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i) out += sep;
        out += items[i];
    }
    return out;
}

} // namespace

struct MonitorEngine::Impl {
    EventCallback event;
    uint64_t startMs = 0;
    std::map<Mac, BssEntry> bss;
    std::map<std::pair<Mac, std::string>, ProbeObservation> probers; // key: client + raw SSID bytes
    std::map<std::string, uint64_t> probeSsidCounts;
    MonitorSummary stats;

    double now() const { return static_cast<double>(steadyMs() - startMs) / 1000.0; }

    void emit(const std::string& text) {
        if (event) event(text);
    }

    BssEntry& getOrCreate(const Mac& id) {
        auto it = bss.find(id);
        if (it != bss.end()) return it->second;
        BssEntry entry;
        entry.bssid = id;
        entry.hasBssid = true;
        entry.fromScan = false;
        entry.fromMonitor = true;
        entry.hiddenSsid = true;
        entry.monitorLastSeenSec = now();
        auto res = bss.emplace(id, std::move(entry));
        return res.first->second;
    }

    void handleBeacon(const Dot11FrameInfo& hdr, const BeaconBody& body, bool probeResponse, int signalDbm,
                      bool hasSignal, uint32_t freqMhz) {
        const Mac& id = hdr.addr3;
        if (isZeroMac(id) || isMulticastMac(id)) return;

        BssEntry& e = getOrCreate(id);
        e.fromMonitor = true;
        e.monitorUpdated = true;
        const bool firstBeaconLike = (e.beaconsSeen + e.probeResponsesSeen) == 0;
        const bool hadPriorBeaconLike = !firstBeaconLike;
        if (probeResponse) ++e.probeResponsesSeen;
        else ++e.beaconsSeen;
        e.monitorLastSeenSec = now();

        if (freqMhz != 0) {
            e.frequencyMhz = freqMhz;
            e.band = bandFromFrequency(freqMhz);
            e.channel = channelFromFrequency(freqMhz);
        }
        if (hasSignal) {
            e.rssiDbm = signalDbm;
            e.hasRssi = true;
            e.signalPercent = qualityFromRssi(signalDbm);
            if (!e.hasMonitorSignal) {
                e.monitorSignalMin = signalDbm;
                e.monitorSignalMax = signalDbm;
                e.hasMonitorSignal = true;
            } else {
                e.monitorSignalMin = std::min(e.monitorSignalMin, signalDbm);
                e.monitorSignalMax = std::max(e.monitorSignalMax, signalDbm);
            }
        }
        e.beaconInterval = body.beaconInterval;
        e.tsf = body.timestamp;
        e.capability = body.capability;

        std::vector<uint8_t> ieBlob;
        if (body.ies && body.iesLength > 0) ieBlob.assign(body.ies, body.ies + body.iesLength);
        if (e.ieBlob != ieBlob) {
            const bool wasHidden = isEmptySsid(e.ssid);
            DecodedIe dec;
            std::vector<IeElement> elements;
            std::string err;
            decodeIeBlob(ieBlob, dec, elements, &err);
            const bool reveals = hadPriorBeaconLike && wasHidden && dec.ssidSeen && !isEmptySsid(dec.ssid);
            e.ieBlob = std::move(ieBlob);
            e.dec = std::move(dec);
            e.ies = std::move(elements);
            e.ieDecodeFailed = !err.empty();
            e.ieDecodeError = err;
            if (reveals) e.ssidRevealed = true;
            deriveBssFields(e);
            if (reveals) {
                std::string msg = "SSID REVEALED  " + macToString(e.bssid) + "  \"" + e.displaySsid() +
                                  "\" (learned from passive monitoring)";
                emit(msg);
            }
        }

        if (firstBeaconLike) {
            std::vector<std::string> parts;
            parts.push_back(std::string(e.fromScan ? "HEARD  " : "NEW BSS  ") + macToString(e.bssid));
            parts.push_back("\"" + e.displaySsid() + "\"");
            if (e.band != 0) {
                std::string where = bandLabel(e.band);
                if (e.channel != 0) where += " ch " + std::to_string(e.channel);
                parts.push_back(where);
            } else if (e.channel != 0) {
                parts.push_back("ch " + std::to_string(e.channel));
            }
            if (e.hasRssi) parts.push_back(std::to_string(e.rssiDbm) + " dBm");
            if (!e.phy.empty()) parts.push_back(e.phy);
            parts.push_back(entrySecurityLabel(e));
            emit(joinList(parts, "  "));
        }
    }

    void handleProbeRequest(const Dot11FrameInfo& hdr, const uint8_t* ies, size_t iesLen) {
        std::vector<uint8_t> ssid;
        bool found = false;
        extractSsidFromIes(ies, iesLen, ssid, &found);
        if (!found || isEmptySsid(ssid)) return; // wildcard probe: counted, not tracked
        const std::string raw(reinterpret_cast<const char*>(ssid.data()), ssid.size());
        const auto key = std::make_pair(hdr.addr2, raw);
        auto it = probers.find(key);
        const bool isNew = it == probers.end();
        const std::string display = sanitizeBytes(ssid.data(), ssid.size());
        if (isNew) {
            ProbeObservation obs;
            obs.mac = hdr.addr2;
            obs.ssid = display;
            obs.count = 1;
            obs.lastSeenSec = now();
            probers.emplace(key, obs);
        } else {
            ++it->second.count;
            it->second.lastSeenSec = now();
        }
        ++probeSsidCounts[display];
        if (isNew) {
            emit("PROBE REQUEST  " + macToString(hdr.addr2) + "  for \"" + display + "\"");
        }
    }

    void handleData(const Dot11FrameInfo& hdr) {
        Mac bssid{};
        Mac client{};
        const DataRole role = classifyDataFrame(hdr, bssid, client);
        if (role == DataRole::None || role == DataRole::Wds) return;
        if (isZeroMac(client) || isMulticastMac(client) || isBroadcastMac(client)) return;
        if (isZeroMac(bssid) || isMulticastMac(bssid)) return;
        if (client == bssid) return;
        auto it = bss.find(bssid);
        if (it == bss.end()) return; // only track clients for BSSes we have seen a beacon/probe response for
        BssEntry& e = it->second;
        e.fromMonitor = true;
        e.monitorUpdated = true;
        auto cit = std::find_if(e.clients.begin(), e.clients.end(),
                                [&](const ClientObservation& c) { return c.mac == client; });
        if (cit == e.clients.end()) {
            ClientObservation obs;
            obs.mac = client;
            obs.frames = 1;
            obs.lastSeenSec = now();
            e.clients.push_back(obs);
            emit("CLIENT  " + macToString(client) + "  active on " + macToString(bssid));
        } else {
            ++cit->frames;
            cit->lastSeenSec = now();
        }
    }
};

MonitorEngine::MonitorEngine() : impl_(new Impl) { impl_->startMs = steadyMs(); }
MonitorEngine::~MonitorEngine() = default;
MonitorEngine::MonitorEngine(MonitorEngine&&) noexcept = default;
MonitorEngine& MonitorEngine::operator=(MonitorEngine&&) noexcept = default;

void MonitorEngine::setEventCallback(EventCallback callback) { impl_->event = std::move(callback); }

void MonitorEngine::seed(const std::vector<BssEntry>& entries) {
    for (const BssEntry& entry : entries) {
        if (!entry.hasBssid) continue;
        impl_->bss[entry.bssid] = entry;
    }
}

void MonitorEngine::feedRadiotap(const uint8_t* data, size_t len, uint32_t fallbackFreqMhz, int fallbackSignalDbm,
                                 bool hasFallbackSignal) {
    RadiotapInfo rt;
    if (!parseRadiotap(data, len, rt)) {
        ++impl_->stats.totalFrames;
        ++impl_->stats.malformed;
        return;
    }
    if (rt.badFcs) {
        ++impl_->stats.totalFrames;
        ++impl_->stats.badFcs;
        return;
    }
    if (rt.headerLength >= len) return;
    const uint8_t* frame = data + rt.headerLength;
    const size_t frameLen = len - rt.headerLength;
    const uint32_t freq = rt.hasFreq ? rt.freqMhz : fallbackFreqMhz;
    const int signal = rt.hasSignal ? rt.signalDbm : fallbackSignalDbm;
    const bool hasSignal = rt.hasSignal || hasFallbackSignal;
    feedFrame(frame, frameLen, signal, hasSignal, freq, rt.fcsAtEnd);
}

void MonitorEngine::feedFrame(const uint8_t* data, size_t len, int signalDbm, bool hasSignal, uint32_t freqMhz,
                              bool fcsAtEnd) {
    ++impl_->stats.totalFrames;
    if (freqMhz != 0) ++impl_->stats.framesPerFreq[freqMhz];
    if (fcsAtEnd) {
        if (len < 4) {
            ++impl_->stats.malformed;
            return;
        }
        len -= 4;
    }
    Dot11FrameInfo hdr;
    if (!parseDot11Header(data, len, hdr)) {
        ++impl_->stats.malformed;
        return;
    }
    if (hdr.type == 0) {
        if (isBeaconFrame(hdr) || isProbeResponseFrame(hdr)) {
            const bool probeResponse = isProbeResponseFrame(hdr);
            BeaconBody body;
            if (parseBeaconOrProbeResponse(data, len, hdr, body)) {
                if (probeResponse) ++impl_->stats.probeResponses;
                else ++impl_->stats.beacons;
                impl_->handleBeacon(hdr, body, probeResponse, signalDbm, hasSignal, freqMhz);
            } else {
                ++impl_->stats.malformed;
            }
        } else if (isProbeRequestFrame(hdr)) {
            ++impl_->stats.probeRequests;
            const uint8_t* ies = nullptr;
            size_t iesLen = 0;
            if (parseProbeRequestIes(data, len, hdr, ies, iesLen)) {
                impl_->handleProbeRequest(hdr, ies, iesLen);
            } else {
                ++impl_->stats.malformed;
            }
        } else {
            ++impl_->stats.otherFrames;
        }
    } else if (hdr.type == 1) {
        ++impl_->stats.controlFrames;
    } else if (hdr.type == 2) {
        ++impl_->stats.dataFrames;
        impl_->handleData(hdr);
    } else {
        ++impl_->stats.otherFrames;
    }
}

std::vector<BssEntry> MonitorEngine::entries() const {
    std::vector<BssEntry> out;
    out.reserve(impl_->bss.size());
    for (const auto& kv : impl_->bss) out.push_back(kv.second);
    return out;
}

MonitorSummary MonitorEngine::summary() const {
    MonitorSummary s = impl_->stats;
    s.elapsedSec = impl_->now();
    s.probers.clear();
    s.probers.reserve(impl_->probers.size());
    for (const auto& kv : impl_->probers) s.probers.push_back(kv.second);
    std::sort(s.probers.begin(), s.probers.end(),
              [](const ProbeObservation& a, const ProbeObservation& b) { return a.count > b.count; });
    s.probedSsidCounts.assign(impl_->probeSsidCounts.begin(), impl_->probeSsidCounts.end());
    std::sort(s.probedSsidCounts.begin(), s.probedSsidCounts.end(),
              [](const auto& a, const auto& b) { return a.second > b.second; });
    return s;
}

double MonitorEngine::elapsedSec() const { return impl_->now(); }

} // namespace wifi

#include "platform.h"

#include <algorithm>

#include "core/util.h"

namespace wifi {

void sortBssEntries(std::vector<BssEntry>& entries) {
    auto score = [](const BssEntry& e) {
        if (e.hasRssi) return e.rssiDbm;
        if (e.signalPercent >= 0) return rssiFromQuality(e.signalPercent);
        return -1000;
    };
    std::stable_sort(entries.begin(), entries.end(), [&](const BssEntry& a, const BssEntry& b) {
        const int sa = score(a);
        const int sb = score(b);
        if (sa != sb) return sa > sb;
        const std::string saName = a.displaySsid();
        const std::string sbName = b.displaySsid();
        if (saName != sbName) return saName < sbName;
        return macToString(a.bssid) < macToString(b.bssid);
    });
}

int chooseDefaultInterface(const std::vector<InterfaceInfo>& interfaces) {
    if (interfaces.empty()) return -1;
    for (size_t i = 0; i < interfaces.size(); ++i) {
        if (interfaces[i].connected) return static_cast<int>(i);
    }
    for (size_t i = 0; i < interfaces.size(); ++i) {
        const std::string mode = toLowerAscii(interfaces[i].mode);
        if (mode.find("monitor") == std::string::npos) return static_cast<int>(i);
    }
    return 0;
}

std::vector<uint32_t> monitorChannelPlan(int bandMask) {
    std::vector<uint32_t> freqs;
    if (bandMask & 1) {
        for (int ch = 1; ch <= 13; ++ch) freqs.push_back(static_cast<uint32_t>(2407 + 5 * ch));
    }
    if (bandMask & 2) {
        static const int channels5[] = {36,  40,  44,  48,  52,  56,  60,  64,  100, 104,
                                        108, 112, 116, 120, 124, 128, 132, 136, 140, 144,
                                        149, 153, 157, 161, 165};
        for (int ch : channels5) freqs.push_back(static_cast<uint32_t>(5000 + 5 * ch));
    }
    if (bandMask & 4) {
        for (int ch = 1; ch <= 233; ch += 4) freqs.push_back(static_cast<uint32_t>(5950 + 5 * ch));
    }
    return freqs;
}

std::unique_ptr<Platform> createPlatform() {
#if defined(_WIN32)
    return createWindowsPlatform();
#elif defined(__linux__)
    return createLinuxPlatform();
#else
    return nullptr;
#endif
}

} // namespace wifi

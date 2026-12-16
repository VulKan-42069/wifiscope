#include "monitor.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <functional>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <net/if.h>
#include <netinet/in.h>
#include <netpacket/packet.h>

#include <linux/nl80211.h>

#include "core/util.h"
#include "platform/linux_netlink.h"

namespace wifi {
namespace {

// Kernel UAPI values from <linux/if_ether.h> and <linux/if_arp.h>. Kept local
// so this file never mixes UAPI <linux/if.h> with libc <net/if.h> (musl and
// glibc differ in how they guard those definitions).
constexpr uint16_t kEthPAll = 0x0003;              // ETH_P_ALL
constexpr uint16_t kArphrdIeee80211 = 801;         // ARPHRD_IEEE80211
constexpr uint16_t kArphrdRadiotap = 803;          // ARPHRD_IEEE80211_RADIOTAP

bool getLinkFlags(const std::string& ifname, short& flags, std::string* err) {
    if (ifname.size() >= IFNAMSIZ) {
        if (err) *err = "interface name is too long";
        return false;
    }
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        if (err) *err = std::string("socket(AF_INET): ") + std::strerror(errno);
        return false;
    }
    ifreq req{};
    std::strncpy(req.ifr_name, ifname.c_str(), IFNAMSIZ - 1);
    const int rc = ioctl(fd, SIOCGIFFLAGS, &req);
    close(fd);
    if (rc < 0) {
        if (err) *err = std::string("ioctl(SIOCGIFFLAGS, ") + ifname + "): " + std::strerror(errno);
        return false;
    }
    flags = req.ifr_flags;
    return true;
}

bool setLinkUp(const std::string& ifname, bool up, std::string* err) {
    if (ifname.size() >= IFNAMSIZ) {
        if (err) *err = "interface name is too long";
        return false;
    }
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        if (err) *err = std::string("socket(AF_INET): ") + std::strerror(errno);
        return false;
    }
    ifreq req{};
    std::strncpy(req.ifr_name, ifname.c_str(), IFNAMSIZ - 1);
    if (ioctl(fd, SIOCGIFFLAGS, &req) < 0) {
        if (err) *err = std::string("ioctl(SIOCGIFFLAGS): ") + std::strerror(errno);
        close(fd);
        return false;
    }
    if (up) req.ifr_flags |= IFF_UP;
    else req.ifr_flags &= static_cast<short>(~IFF_UP);
    if (ioctl(fd, SIOCSIFFLAGS, &req) < 0) {
        if (err) *err = std::string("ioctl(SIOCSIFFLAGS): ") + std::strerror(errno);
        close(fd);
        return false;
    }
    close(fd);
    return true;
}

} // namespace

bool linuxMonitorAvailable(std::string* reason) {
    if (geteuid() != 0) {
        if (reason) *reason = "monitor mode requires root (CAP_NET_ADMIN); run with sudo.";
        return false;
    }
    if (reason) reason->clear();
    return true;
}

bool runLinuxMonitor(const InterfaceInfo& iface, const MonitorOptions& opts, MonitorEngine& engine,
                     std::string* err) {
    if (geteuid() != 0) {
        if (err) *err = "monitor mode requires root (CAP_NET_ADMIN); run with sudo.";
        return false;
    }
    if (iface.nativeIndex < 0 || iface.id.empty()) {
        if (err) *err = "interface has no ifindex/name";
        return false;
    }
    const std::string& ifname = iface.id;
    const int ifindex = iface.nativeIndex;
    auto log = [&](const std::string& msg) {
        if (opts.log) opts.log(msg);
    };

    LinuxNetlink nl;
    if (!nl.resolve(err)) return false;

    uint32_t originalType = 0;
    if (!nl.interfaceType(ifindex, originalType, err)) return false;

    short originalFlags = 0;
    if (!getLinkFlags(ifname, originalFlags, err)) return false;
    const bool wasUp = (originalFlags & IFF_UP) != 0;
    bool typeChanged = false;

    auto restore = [&]() {
        std::string ignore;
        if (typeChanged) {
            setLinkUp(ifname, false, &ignore);
            if (!nl.setInterfaceType(ifindex, originalType, &ignore)) {
                log("[monitor] warning: could not restore interface type: " + ignore);
            }
            if (wasUp) setLinkUp(ifname, true, &ignore);
            typeChanged = false;
        } else if (!wasUp) {
            setLinkUp(ifname, false, &ignore);
        }
    };
    struct RestoreGuard {
        std::function<void()> fn;
        ~RestoreGuard() {
            if (fn) fn();
        }
    } guard{restore};

    if (originalType != NL80211_IFTYPE_MONITOR) {
        log("[monitor] switching " + ifname + " to monitor mode" +
            (wasUp ? " (normal Wi-Fi will be disconnected until monitoring ends)" : ""));
        if (!setLinkUp(ifname, false, err)) return false;
        if (!nl.setInterfaceType(ifindex, NL80211_IFTYPE_MONITOR, err)) {
            const std::string typeErr = err ? *err : std::string("failed to set monitor mode");
            std::string ignored;
            if (wasUp) setLinkUp(ifname, true, &ignored);
            if (err) *err = typeErr;
            return false;
        }
        typeChanged = true;
        if (!setLinkUp(ifname, true, err)) return false;
    } else if (!wasUp) {
        if (!setLinkUp(ifname, true, err)) return false;
    }

    // Channel selection. --channel needs a band to disambiguate 2.4/5/6 GHz.
    uint32_t fixedFreq = 0;
    if (opts.freqMhz != 0) {
        fixedFreq = opts.freqMhz;
    } else if (opts.channel != 0) {
        int band = 0;
        const int mask = opts.bandMask & 7;
        if (mask == 1) band = 2;
        else if (mask == 2) band = 5;
        else if (mask == 4) band = 6;
        else if (mask == 0) band = 0;
        else band = opts.channel <= 14 ? 2 : 5;
        fixedFreq = frequencyFromChannel(band, opts.channel);
        if (fixedFreq == 0) {
            if (err) {
                *err = "invalid channel " + std::to_string(opts.channel) +
                       "; use --band 2.4|5|6 together with --channel, or use --freq <MHz>";
            }
            return false;
        }
    }
    const bool hopping = fixedFreq == 0;
    std::vector<uint32_t> freqs;
    if (hopping) {
        freqs = monitorChannelPlan(opts.bandMask);
        if (freqs.empty()) {
            if (err) *err = "no channels selected for hopping (band mask is empty)";
            return false;
        }
    }
    uint32_t currentFreq = hopping ? freqs.front() : fixedFreq;
    bool hopWarned = false;
    {
        std::string chErr;
        if (!nl.setChannel(ifindex, currentFreq, &chErr)) {
            if (!hopping) {
                if (err) *err = "could not set channel " + std::to_string(currentFreq) + " MHz: " + chErr;
                return false;
            }
            hopWarned = true;
            log("[monitor] could not set initial channel " + std::to_string(currentFreq) + " MHz: " + chErr);
        }
    }

    const int fd = socket(AF_PACKET, SOCK_RAW, htons(kEthPAll));
    if (fd < 0) {
        if (err) *err = std::string("socket(AF_PACKET): ") + std::strerror(errno);
        return false;
    }
    struct FdGuard {
        int fd;
        ~FdGuard() {
            if (fd >= 0) close(fd);
        }
    } fdGuard{fd};
    int rcvbuf = 4 << 20;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
    sockaddr_ll sll{};
    sll.sll_family = AF_PACKET;
    sll.sll_protocol = htons(kEthPAll);
    sll.sll_ifindex = ifindex;
    if (bind(fd, reinterpret_cast<sockaddr*>(&sll), sizeof(sll)) < 0) {
        if (err) *err = std::string("bind(AF_PACKET, ") + ifname + "): " + std::strerror(errno);
        return false;
    }

    if (hopping) {
        std::string bands;
        if (opts.bandMask & 1) bands += "2.4";
        if (opts.bandMask & 2) {
            if (!bands.empty()) bands += "+";
            bands += "5";
        }
        if (opts.bandMask & 4) {
            if (!bands.empty()) bands += "+";
            bands += "6";
        }
        log("[monitor] capturing on " + ifname + " while hopping " + std::to_string(freqs.size()) +
            " channels across " + bands + " GHz" +
            (opts.durationSec > 0.0 ? " for " + formatDuration(opts.durationSec) : "") + " (Ctrl+C to stop)");
    } else {
        log("[monitor] capturing on " + ifname + " on " + std::to_string(fixedFreq) + " MHz (" +
            std::to_string(channelFromFrequency(fixedFreq)) + ", " + bandLabel(bandFromFrequency(fixedFreq)) +
            "); Ctrl+C to stop");
    }

    const uint64_t dwellMs = 90;
    size_t freqIndex = 0;
    const uint64_t startMs = steadyMs();
    uint64_t channelStart = startMs;
    uint64_t lastHeartbeat = startMs;
    const uint64_t durationMs = opts.durationSec > 0.0
                                    ? static_cast<uint64_t>(opts.durationSec * 1000.0)
                                    : 0;
    uint8_t buffer[65536];

    while (true) {
        if (opts.stopRequested && opts.stopRequested()) break;
        uint64_t now = steadyMs();
        if (durationMs != 0 && now - startMs >= durationMs) break;

        if (hopping && now - channelStart >= dwellMs) {
            freqIndex = (freqIndex + 1) % freqs.size();
            std::string chErr;
            if (nl.setChannel(ifindex, freqs[freqIndex], &chErr)) {
                currentFreq = freqs[freqIndex];
            } else if (!hopWarned) {
                hopWarned = true;
                log("[monitor] channel changes are failing (" + chErr + "); capture may stay on " +
                    std::to_string(currentFreq) + " MHz");
            }
            channelStart = steadyMs();
            continue;
        }

        int timeoutMs = 200;
        if (hopping) {
            const uint64_t elapsed = now - channelStart;
            timeoutMs = elapsed >= dwellMs ? 0 : static_cast<int>(dwellMs - elapsed);
        }
        pollfd pfd{fd, POLLIN, 0};
        const int pr = poll(&pfd, 1, timeoutMs);
        if (pr < 0) {
            if (errno == EINTR) continue;
            if (err) *err = std::string("poll(AF_PACKET): ") + std::strerror(errno);
            return false;
        }
        if (pr > 0) {
            for (int burst = 0; burst < 128; ++burst) {
                sockaddr_ll from{};
                socklen_t fromLen = sizeof(from);
                const ssize_t n = recvfrom(fd, buffer, sizeof(buffer), MSG_DONTWAIT,
                                           reinterpret_cast<sockaddr*>(&from), &fromLen);
                if (n < 0) {
                    if (errno == EINTR) continue;
                    break;
                }
                if (n == 0) continue;
                if (from.sll_hatype == kArphrdRadiotap) {
                    engine.feedRadiotap(buffer, static_cast<size_t>(n), currentFreq, 0, false);
                } else if (from.sll_hatype == kArphrdIeee80211) {
                    engine.feedFrame(buffer, static_cast<size_t>(n), 0, false, currentFreq, false);
                } else {
                    // Some drivers expose a different hatype in monitor mode. Use the
                    // radiotap header length as a sanity check for the fallback path.
                    bool radiotap = false;
                    if (n >= 8 && buffer[0] == 0) {
                        uint16_t hlen = 0;
                        std::memcpy(&hlen, buffer + 2, sizeof(hlen));
                        radiotap = hlen >= 8 && hlen <= static_cast<size_t>(n);
                    }
                    if (radiotap) engine.feedRadiotap(buffer, static_cast<size_t>(n), currentFreq, 0, false);
                    else engine.feedFrame(buffer, static_cast<size_t>(n), 0, false, currentFreq, false);
                }
            }
        }
        if (opts.log && steadyMs() - lastHeartbeat >= 5000) {
            lastHeartbeat = steadyMs();
            const MonitorSummary summary = engine.summary();
            log("[monitor] " + formatDuration(static_cast<double>(lastHeartbeat - startMs) / 1000.0) +
                " elapsed, " + std::to_string(summary.totalFrames) + " frames, " +
                std::to_string(summary.beacons) + " beacons, " +
                std::to_string(summary.probeRequests) + " probe requests");
        }
    }
    if (err) err->clear();
    return true;
}

} // namespace wifi

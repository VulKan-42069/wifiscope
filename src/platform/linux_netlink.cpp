#include "linux_netlink.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <ctime>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <linux/genetlink.h>
#include <linux/netlink.h>
#include <linux/nl80211.h>

#include "core/ie_parser.h"
#include "core/util.h"

namespace wifi {
namespace {

constexpr size_t align4(size_t value) { return (value + 3u) & ~static_cast<size_t>(3u); }
constexpr size_t kAttrHdr = 4;
constexpr uint16_t kNestedFlag = 1u << 15;

void addAttrRaw(std::vector<uint8_t>& out, uint16_t type, const void* data, size_t len) {
    const uint16_t alen = static_cast<uint16_t>(kAttrHdr + len);
    uint8_t header[4];
    std::memcpy(header, &alen, 2);
    std::memcpy(header + 2, &type, 2);
    out.insert(out.end(), header, header + 4);
    if (len > 0) {
        const auto* bytes = static_cast<const uint8_t*>(data);
        out.insert(out.end(), bytes, bytes + len);
    }
    const size_t padded = align4(alen);
    out.insert(out.end(), padded - alen, 0);
}

void addU32(std::vector<uint8_t>& out, uint16_t type, uint32_t value) { addAttrRaw(out, type, &value, 4); }
void addString(std::vector<uint8_t>& out, uint16_t type, const char* value) {
    addAttrRaw(out, type, value, std::strlen(value) + 1);
}
void addNested(std::vector<uint8_t>& out, uint16_t type, const std::vector<uint8_t>& inner) {
    addAttrRaw(out, static_cast<uint16_t>(type | kNestedFlag), inner.data(), inner.size());
}

template <typename Fn>
void forEachAttr(const uint8_t* data, size_t len, Fn&& fn) {
    size_t off = 0;
    while (off + kAttrHdr <= len) {
        uint16_t alen = 0;
        uint16_t atype = 0;
        std::memcpy(&alen, data + off, 2);
        std::memcpy(&atype, data + off + 2, 2);
        if (alen < kAttrHdr || off + alen > len) break;
        fn(static_cast<uint16_t>(atype & 0x3FFF), data + off + kAttrHdr, static_cast<size_t>(alen) - kAttrHdr);
        const size_t step = align4(alen);
        if (step == 0) break;
        off += step;
    }
}

template <typename T>
T attrNum(const uint8_t* p, size_t len, T fallback) {
    if (len < sizeof(T)) return fallback;
    T value{};
    std::memcpy(&value, p, sizeof(T));
    return value;
}

std::string attrString(const uint8_t* p, size_t len) {
    size_t n = 0;
    while (n < len && p[n] != 0) ++n;
    return std::string(reinterpret_cast<const char*>(p), n);
}

std::string nlErrnoText(int err) { return std::string(std::strerror(err)) + " (" + std::to_string(err) + ")"; }

std::string nlErrorHint(int err, const char* what) {
    std::string msg = std::string(what) + ": " + nlErrnoText(err);
    if (err == EPERM || err == EACCES) {
        msg += " — this operation requires root (CAP_NET_ADMIN). Run with sudo.";
    } else if (err == EOPNOTSUPP || err == ENOTSUP) {
        msg += " — the driver/adapter does not support this operation.";
    } else if (err == EBUSY) {
        msg += " — the interface is busy.";
    }
    return msg;
}

std::string iftypeName(uint32_t type) {
    switch (type) {
        case NL80211_IFTYPE_ADHOC: return "Ad-hoc";
        case NL80211_IFTYPE_STATION: return "Station";
        case NL80211_IFTYPE_AP: return "AP";
        case NL80211_IFTYPE_AP_VLAN: return "AP VLAN";
        case NL80211_IFTYPE_WDS: return "WDS";
        case NL80211_IFTYPE_MONITOR: return "Monitor";
        case NL80211_IFTYPE_MESH_POINT: return "Mesh";
        case NL80211_IFTYPE_P2P_CLIENT: return "P2P client";
        case NL80211_IFTYPE_P2P_GO: return "P2P GO";
        case NL80211_IFTYPE_P2P_DEVICE: return "P2P device";
        case NL80211_IFTYPE_OCB: return "OCB";
        case NL80211_IFTYPE_NAN: return "NAN";
        default: return "Type " + std::to_string(type);
    }
}

// Parses attributes common to GET_INTERFACE replies. Returns false if the
// message has no ifindex.
struct ParsedInterface {
    bool valid = false;
    int ifindex = -1;
    uint32_t iftype = 0;
    std::string ifname;
    std::string mac;
    std::string wiphyName;
    uint32_t wiphy = 0;
    std::vector<uint8_t> ssid;
    Mac bssid{};
    bool hasBssid = false;
    uint32_t freq = 0;
};

ParsedInterface parseInterfaceAttrs(const uint8_t* attrs, size_t len) {
    ParsedInterface p;
    forEachAttr(attrs, len, [&](uint16_t type, const uint8_t* v, size_t n) {
        switch (type) {
            case NL80211_ATTR_IFINDEX:
                p.ifindex = static_cast<int>(attrNum<uint32_t>(v, n, 0));
                break;
            case NL80211_ATTR_IFTYPE:
                p.iftype = attrNum<uint32_t>(v, n, 0);
                break;
            case NL80211_ATTR_IFNAME:
                p.ifname = attrString(v, n);
                break;
            case NL80211_ATTR_MAC:
                if (n >= 6) p.mac = macToString(Mac{v[0], v[1], v[2], v[3], v[4], v[5]});
                break;
            case NL80211_ATTR_WIPHY:
                p.wiphy = attrNum<uint32_t>(v, n, 0);
                break;
            case NL80211_ATTR_WIPHY_NAME:
                p.wiphyName = attrString(v, n);
                break;
            case NL80211_ATTR_SSID:
                p.ssid.assign(v, v + n);
                break;
            case NL80211_ATTR_BSSID:
                if (n >= 6) {
                    std::copy(v, v + 6, p.bssid.begin());
                    p.hasBssid = true;
                }
                break;
            case NL80211_ATTR_WIPHY_FREQ:
                p.freq = attrNum<uint32_t>(v, n, 0);
                break;
            default:
                break;
        }
    });
    p.valid = p.ifindex >= 0;
    return p;
}

} // namespace

LinuxNetlink::LinuxNetlink() = default;

LinuxNetlink::~LinuxNetlink() {
    if (fd_ >= 0) close(fd_);
}

bool LinuxNetlink::open(std::string* err) {
    if (fd_ >= 0) return true;
    fd_ = socket(AF_NETLINK, SOCK_RAW, NETLINK_GENERIC);
    if (fd_ < 0) {
        if (err) *err = std::string("socket(NETLINK_GENERIC): ") + std::strerror(errno);
        return false;
    }
    int rcvbuf = 1 << 20;
    setsockopt(fd_, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
    sockaddr_nl local{};
    local.nl_family = AF_NETLINK;
    local.nl_pid = 0;
    if (bind(fd_, reinterpret_cast<sockaddr*>(&local), sizeof(local)) < 0) {
        if (err) *err = std::string("bind(NETLINK_GENERIC): ") + std::strerror(errno);
        close(fd_);
        fd_ = -1;
        return false;
    }
    return true;
}

bool LinuxNetlink::sendGenl(uint16_t type, uint16_t flags, uint8_t cmd, uint8_t version,
                            const std::vector<uint8_t>& attrs, uint32_t& seq, std::string* err) {
    if (fd_ < 0) {
        if (!open(err)) return false;
    }
    seq = ++seq_;
    const size_t len = NLMSG_HDRLEN + GENL_HDRLEN + attrs.size();
    std::vector<uint8_t> buf(len, 0);
    auto* nlh = reinterpret_cast<nlmsghdr*>(buf.data());
    nlh->nlmsg_len = static_cast<uint32_t>(len);
    nlh->nlmsg_type = type;
    nlh->nlmsg_flags = static_cast<uint16_t>(NLM_F_REQUEST | flags);
    nlh->nlmsg_seq = seq;
    nlh->nlmsg_pid = 0;
    auto* gh = reinterpret_cast<genlmsghdr*>(buf.data() + NLMSG_HDRLEN);
    gh->cmd = cmd;
    gh->version = version;
    gh->reserved = 0;
    if (!attrs.empty()) {
        std::memcpy(buf.data() + NLMSG_HDRLEN + GENL_HDRLEN, attrs.data(), attrs.size());
    }
    const ssize_t n = send(fd_, buf.data(), len, 0);
    if (n < 0 || static_cast<size_t>(n) != len) {
        if (err) *err = std::string("send(netlink): ") + std::strerror(errno);
        return false;
    }
    return true;
}

bool LinuxNetlink::resolve(std::string* err) {
    if (resolved_) return true;
    if (!open(err)) return false;
    std::vector<uint8_t> attrs;
    addString(attrs, CTRL_ATTR_FAMILY_NAME, "nl80211");
    uint32_t seq = 0;
    if (!sendGenl(GENL_ID_CTRL, 0, CTRL_CMD_GETFAMILY, 1, attrs, seq, err)) return false;
    GenlMsg reply;
    int kerr = 0;
    if (!singleReply(seq, reply, 3000, kerr, err)) return false;
    if (kerr != 0) {
        if (err) *err = nlErrorHint(kerr, "resolve nl80211 family");
        return false;
    }
    uint16_t family = 0;
    int scanGroup = 0;
    forEachAttr(reply.attrs.data(), reply.attrs.size(), [&](uint16_t type, const uint8_t* v, size_t n) {
        if (type == CTRL_ATTR_FAMILY_ID && n >= 2) {
            std::memcpy(&family, v, 2);
        } else if (type == CTRL_ATTR_MCAST_GROUPS) {
            forEachAttr(v, n, [&](uint16_t /*groupType*/, const uint8_t* gv, size_t gn) {
                std::string name;
                uint32_t id = 0;
                forEachAttr(gv, gn, [&](uint16_t gt, const uint8_t* x, size_t xn) {
                    if (gt == CTRL_ATTR_MCAST_GRP_NAME) name = attrString(x, xn);
                    else if (gt == CTRL_ATTR_MCAST_GRP_ID) id = attrNum<uint32_t>(x, xn, 0);
                });
                if (name == "scan") scanGroup = static_cast<int>(id);
            });
        }
    });
    if (family == 0) {
        if (err) *err = "nl80211 generic-netlink family is not available (cfg80211/nl80211 missing?)";
        return false;
    }
    familyId_ = family;
    scanGroupId_ = scanGroup;
    resolved_ = true;
    return true;
}

bool LinuxNetlink::waitAck(uint32_t seq, int timeoutMs, int& kernelError, std::string* err) {
    kernelError = 0;
    const uint64_t deadline = steadyMs() + static_cast<uint64_t>(timeoutMs > 0 ? timeoutMs : 0);
    for (;;) {
        const uint64_t now = steadyMs();
        const int remain = deadline > now ? static_cast<int>(deadline - now) : 0;
        if (remain <= 0) {
            if (err) *err = "timed out waiting for a netlink acknowledgement";
            return false;
        }
        pollfd pfd{fd_, POLLIN, 0};
        const int pr = poll(&pfd, 1, remain);
        if (pr < 0) {
            if (errno == EINTR) continue;
            if (err) *err = std::string("poll(netlink): ") + std::strerror(errno);
            return false;
        }
        if (pr == 0) {
            if (err) *err = "timed out waiting for a netlink acknowledgement";
            return false;
        }
        uint8_t buf[16384];
        ssize_t n = recv(fd_, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            if (err) *err = std::string("recv(netlink): ") + std::strerror(errno);
            return false;
        }
        unsigned int len = static_cast<unsigned int>(n);
        for (nlmsghdr* h = reinterpret_cast<nlmsghdr*>(buf); NLMSG_OK(h, len); h = NLMSG_NEXT(h, len)) {
            if (h->nlmsg_seq != seq) continue; // multicast events / unrelated replies
            if (h->nlmsg_type == NLMSG_ERROR) {
                int code = 0;
                if (h->nlmsg_len >= NLMSG_HDRLEN + sizeof(int)) {
                    std::memcpy(&code, NLMSG_DATA(h), sizeof(int));
                }
                kernelError = code == 0 ? 0 : -code;
                return true;
            }
            if (h->nlmsg_type == NLMSG_DONE) {
                kernelError = 0;
                return true;
            }
        }
    }
}

bool LinuxNetlink::singleReply(uint32_t seq, GenlMsg& out, int timeoutMs, int& kernelError, std::string* err) {
    kernelError = 0;
    const uint64_t deadline = steadyMs() + static_cast<uint64_t>(timeoutMs > 0 ? timeoutMs : 0);
    for (;;) {
        const uint64_t now = steadyMs();
        const int remain = deadline > now ? static_cast<int>(deadline - now) : 0;
        if (remain <= 0) {
            if (err) *err = "timed out waiting for a netlink reply";
            return false;
        }
        pollfd pfd{fd_, POLLIN, 0};
        const int pr = poll(&pfd, 1, remain);
        if (pr < 0) {
            if (errno == EINTR) continue;
            if (err) *err = std::string("poll(netlink): ") + std::strerror(errno);
            return false;
        }
        if (pr == 0) {
            if (err) *err = "timed out waiting for a netlink reply";
            return false;
        }
        uint8_t buf[16384];
        ssize_t n = recv(fd_, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            if (err) *err = std::string("recv(netlink): ") + std::strerror(errno);
            return false;
        }
        unsigned int len = static_cast<unsigned int>(n);
        for (nlmsghdr* h = reinterpret_cast<nlmsghdr*>(buf); NLMSG_OK(h, len); h = NLMSG_NEXT(h, len)) {
            if (h->nlmsg_seq != seq) continue;
            if (h->nlmsg_type == NLMSG_ERROR) {
                int code = 0;
                if (h->nlmsg_len >= NLMSG_HDRLEN + sizeof(int)) {
                    std::memcpy(&code, NLMSG_DATA(h), sizeof(int));
                }
                if (code == 0) continue; // pure ACK; wait for the payload
                kernelError = -code;
                return true;
            }
            if (h->nlmsg_type == NLMSG_DONE) {
                if (err) *err = "unexpected NLMSG_DONE";
                return false;
            }
            const size_t payload = h->nlmsg_len - NLMSG_HDRLEN;
            if (payload < GENL_HDRLEN) continue;
            const auto* gh = reinterpret_cast<const genlmsghdr*>(NLMSG_DATA(h));
            out.cmd = gh->cmd;
            const uint8_t* base = static_cast<const uint8_t*>(NLMSG_DATA(h));
            out.attrs.assign(base + GENL_HDRLEN, base + h->nlmsg_len);
            return true;
        }
    }
}

bool LinuxNetlink::receiveDump(uint32_t seq, std::vector<GenlMsg>& out, int timeoutMs, int& kernelError,
                               std::string* err) {
    kernelError = 0;
    out.clear();
    const uint64_t deadline = steadyMs() + static_cast<uint64_t>(timeoutMs > 0 ? timeoutMs : 0);
    for (;;) {
        const uint64_t now = steadyMs();
        const int remain = deadline > now ? static_cast<int>(deadline - now) : 0;
        if (remain <= 0) {
            if (err) *err = "timed out waiting for netlink dump";
            return false;
        }
        pollfd pfd{fd_, POLLIN, 0};
        const int pr = poll(&pfd, 1, remain);
        if (pr < 0) {
            if (errno == EINTR) continue;
            if (err) *err = std::string("poll(netlink): ") + std::strerror(errno);
            return false;
        }
        if (pr == 0) {
            if (err) *err = "timed out waiting for netlink dump";
            return false;
        }
        uint8_t buf[65536];
        ssize_t n = recv(fd_, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            if (err) *err = std::string("recv(netlink): ") + std::strerror(errno);
            return false;
        }
        unsigned int len = static_cast<unsigned int>(n);
        for (nlmsghdr* h = reinterpret_cast<nlmsghdr*>(buf); NLMSG_OK(h, len); h = NLMSG_NEXT(h, len)) {
            if (h->nlmsg_seq != seq) continue;
            if (h->nlmsg_type == NLMSG_DONE) return true;
            if (h->nlmsg_type == NLMSG_ERROR) {
                int code = 0;
                if (h->nlmsg_len >= NLMSG_HDRLEN + sizeof(int)) {
                    std::memcpy(&code, NLMSG_DATA(h), sizeof(int));
                }
                if (code == 0) continue;
                kernelError = -code;
                return true;
            }
            if (h->nlmsg_type != familyId_) continue;
            const size_t payload = h->nlmsg_len - NLMSG_HDRLEN;
            if (payload < GENL_HDRLEN) continue;
            const auto* gh = reinterpret_cast<const genlmsghdr*>(NLMSG_DATA(h));
            GenlMsg msg;
            msg.cmd = gh->cmd;
            const uint8_t* base = static_cast<const uint8_t*>(NLMSG_DATA(h));
            msg.attrs.assign(base + GENL_HDRLEN, base + h->nlmsg_len);
            out.push_back(std::move(msg));
        }
    }
}

bool LinuxNetlink::joinScanGroup(std::string* err) {
    if (joined_) return true;
    if (scanGroupId_ <= 0) {
        if (err) *err = "nl80211 has no \"scan\" multicast group";
        return false;
    }
    int group = scanGroupId_;
    if (setsockopt(fd_, SOL_NETLINK, NETLINK_ADD_MEMBERSHIP, &group, sizeof(group)) < 0) {
        if (err) *err = std::string("NETLINK_ADD_MEMBERSHIP(scan): ") + std::strerror(errno);
        return false;
    }
    joined_ = true;
    return true;
}

bool LinuxNetlink::waitScanResults(int timeoutMs, std::string* err) {
    const uint64_t deadline = steadyMs() + static_cast<uint64_t>(timeoutMs > 0 ? timeoutMs : 0);
    for (;;) {
        const uint64_t now = steadyMs();
        const int remain = deadline > now ? static_cast<int>(deadline - now) : 0;
        if (remain <= 0) {
            if (err) *err = "scan did not complete within " + formatDuration(static_cast<double>(timeoutMs) / 1000.0) +
                            " (no NEW_SCAN_RESULTS notification); showing cached results";
            return false;
        }
        pollfd pfd{fd_, POLLIN, 0};
        const int pr = poll(&pfd, 1, remain);
        if (pr < 0) {
            if (errno == EINTR) continue;
            if (err) *err = std::string("poll(netlink): ") + std::strerror(errno);
            return false;
        }
        if (pr == 0) {
            if (err) *err = "scan did not complete before the timeout; showing cached results";
            return false;
        }
        uint8_t buf[32768];
        ssize_t n = recv(fd_, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            if (err) *err = std::string("recv(netlink): ") + std::strerror(errno);
            return false;
        }
        unsigned int len = static_cast<unsigned int>(n);
        for (nlmsghdr* h = reinterpret_cast<nlmsghdr*>(buf); NLMSG_OK(h, len); h = NLMSG_NEXT(h, len)) {
            if (h->nlmsg_type != familyId_) continue;
            if (h->nlmsg_len < NLMSG_HDRLEN + GENL_HDRLEN) continue;
            const auto* gh = reinterpret_cast<const genlmsghdr*>(NLMSG_DATA(h));
            if (gh->cmd == NL80211_CMD_NEW_SCAN_RESULTS) return true;
            if (gh->cmd == NL80211_CMD_SCAN_ABORTED) {
                if (err) *err = "the driver aborted the scan";
                return false;
            }
        }
    }
}

bool LinuxNetlink::interfaces(std::vector<InterfaceInfo>& out, std::string* err) {
    out.clear();
    if (!resolve(err)) return false;
    std::vector<uint8_t> attrs;
    uint32_t seq = 0;
    if (!sendGenl(familyId_, NLM_F_DUMP, NL80211_CMD_GET_INTERFACE, 0, attrs, seq, err)) return false;
    std::vector<GenlMsg> msgs;
    int kerr = 0;
    if (!receiveDump(seq, msgs, 5000, kerr, err)) return false;
    if (kerr != 0) {
        if (err) *err = nlErrorHint(kerr, "nl80211 get interfaces");
        return false;
    }
    for (const GenlMsg& msg : msgs) {
        const ParsedInterface p = parseInterfaceAttrs(msg.attrs.data(), msg.attrs.size());
        if (!p.valid) continue;
        InterfaceInfo info;
        info.nativeIndex = p.ifindex;
        info.id = p.ifname.empty() ? ("if" + std::to_string(p.ifindex)) : p.ifname;
        info.name = info.id;
        info.description = "wiphy " + std::to_string(p.wiphy) +
                           (p.wiphyName.empty() ? "" : " (" + p.wiphyName + ")");
        info.address = "ifindex " + std::to_string(p.ifindex) + ", wiphy " + std::to_string(p.wiphy);
        info.mac = p.mac;
        info.mode = iftypeName(p.iftype);
        info.state = p.ssid.empty() ? "Disconnected" : "Connected";
        info.connected = !p.ssid.empty();
        if (info.connected) {
            info.connectedSsid = formatSsid(p.ssid);
            if (p.hasBssid) info.connectedBssid = macToString(p.bssid);
        }
        info.freqMhz = p.freq;
        info.channel = channelFromFrequency(p.freq);
        info.radioOn = true;
        out.push_back(std::move(info));
    }
    return true;
}

bool LinuxNetlink::interfaceType(int ifindex, uint32_t& type, std::string* err) {
    type = 0;
    if (!resolve(err)) return false;
    std::vector<uint8_t> attrs;
    uint32_t seq = 0;
    if (!sendGenl(familyId_, NLM_F_DUMP, NL80211_CMD_GET_INTERFACE, 0, attrs, seq, err)) return false;
    std::vector<GenlMsg> msgs;
    int kerr = 0;
    if (!receiveDump(seq, msgs, 5000, kerr, err)) return false;
    if (kerr != 0) {
        if (err) *err = nlErrorHint(kerr, "nl80211 get interface");
        return false;
    }
    for (const GenlMsg& msg : msgs) {
        const ParsedInterface p = parseInterfaceAttrs(msg.attrs.data(), msg.attrs.size());
        if (p.valid && p.ifindex == ifindex) {
            type = p.iftype;
            return true;
        }
    }
    if (err) *err = "wireless interface ifindex " + std::to_string(ifindex) + " not found";
    return false;
}

bool LinuxNetlink::setInterfaceType(int ifindex, uint32_t iftype, std::string* err) {
    if (!resolve(err)) return false;
    std::vector<uint8_t> attrs;
    addU32(attrs, NL80211_ATTR_IFINDEX, static_cast<uint32_t>(ifindex));
    addU32(attrs, NL80211_ATTR_IFTYPE, iftype);
    uint32_t seq = 0;
    if (!sendGenl(familyId_, NLM_F_ACK, NL80211_CMD_SET_INTERFACE, 0, attrs, seq, err)) return false;
    int kerr = 0;
    if (!waitAck(seq, 3000, kerr, err)) return false;
    if (kerr != 0) {
        if (err) *err = nlErrorHint(kerr, "nl80211 set interface type");
        return false;
    }
    return true;
}

bool LinuxNetlink::setChannel(int ifindex, uint32_t freqMhz, std::string* err) {
    if (!resolve(err)) return false;
    std::vector<uint8_t> attrs;
    addU32(attrs, NL80211_ATTR_IFINDEX, static_cast<uint32_t>(ifindex));
    addU32(attrs, NL80211_ATTR_WIPHY_FREQ, freqMhz);
    addU32(attrs, NL80211_ATTR_CHANNEL_WIDTH, NL80211_CHAN_WIDTH_20_NOHT);
    addU32(attrs, NL80211_ATTR_CENTER_FREQ1, freqMhz);
    uint32_t seq = 0;
    if (!sendGenl(familyId_, NLM_F_ACK, NL80211_CMD_SET_WIPHY, 0, attrs, seq, err)) return false;
    int kerr = 0;
    if (!waitAck(seq, 3000, kerr, err)) return false;
    if (kerr != 0) {
        if (err) *err = nlErrorHint(kerr, "nl80211 set channel");
        return false;
    }
    return true;
}

bool LinuxNetlink::triggerScan(int ifindex, double timeoutSec, std::string* err) {
    if (!resolve(err)) return false;
    if (scanGroupId_ > 0 && !joined_) {
        std::string joinErr;
        if (!joinScanGroup(&joinErr)) {
            // Continue without notifications; a timed fallback below is used.
        }
    }
    std::vector<uint8_t> ssids;
    addAttrRaw(ssids, 1, nullptr, 0); // wildcard SSID
    std::vector<uint8_t> attrs;
    addU32(attrs, NL80211_ATTR_IFINDEX, static_cast<uint32_t>(ifindex));
    addNested(attrs, NL80211_ATTR_SCAN_SSIDS, ssids);
    uint32_t seq = 0;
    if (!sendGenl(familyId_, NLM_F_ACK, NL80211_CMD_TRIGGER_SCAN, 0, attrs, seq, err)) return false;
    int kerr = 0;
    if (!waitAck(seq, 3000, kerr, err)) return false;
    if (kerr != 0 && kerr != EBUSY && kerr != EALREADY) {
        if (err) *err = nlErrorHint(kerr, "nl80211 trigger scan"); // includes the sudo hint
        return false;
    }
    const int timeoutMs = static_cast<int>((timeoutSec > 0.0 ? timeoutSec : 8.0) * 1000.0);
    if (joined_) return waitScanResults(timeoutMs, err);
    // No multicast subscription: wait a conservative fixed period for the driver.
    const int waitMs = timeoutMs > 4500 ? 4200 : timeoutMs;
    for (int waited = 0; waited < waitMs; waited += 100) {
        timespec ts{0, 100 * 1000 * 1000};
        nanosleep(&ts, nullptr);
    }
    return true;
}

bool LinuxNetlink::scanDump(int ifindex, std::vector<BssEntry>& out, std::string* err) {
    out.clear();
    if (!resolve(err)) return false;
    std::vector<uint8_t> attrs;
    addU32(attrs, NL80211_ATTR_IFINDEX, static_cast<uint32_t>(ifindex));
    uint32_t seq = 0;
    if (!sendGenl(familyId_, NLM_F_DUMP, NL80211_CMD_GET_SCAN, 0, attrs, seq, err)) return false;
    std::vector<GenlMsg> msgs;
    int kerr = 0;
    if (!receiveDump(seq, msgs, 6000, kerr, err)) return false;
    if (kerr != 0) {
        if (err) *err = nlErrorHint(kerr, "nl80211 get scan");
        return false;
    }
    for (const GenlMsg& msg : msgs) {
        forEachAttr(msg.attrs.data(), msg.attrs.size(), [&](uint16_t type, const uint8_t* v, size_t n) {
            if (type != NL80211_ATTR_BSS) return;
            BssEntry b;
            b.fromScan = true;
            std::vector<uint8_t> infoElems;
            std::vector<uint8_t> beaconElems;
            uint32_t status = 0;
            bool hasStatus = false;
            forEachAttr(v, n, [&](uint16_t bt, const uint8_t* bv, size_t bn) {
                switch (bt) {
                    case NL80211_BSS_BSSID:
                        if (bn >= 6) {
                            std::copy(bv, bv + 6, b.bssid.begin());
                            b.hasBssid = !isZeroMac(b.bssid);
                        }
                        break;
                    case NL80211_BSS_FREQUENCY:
                        b.frequencyMhz = attrNum<uint32_t>(bv, bn, 0);
                        break;
                    case NL80211_BSS_TSF:
                        b.tsf = attrNum<uint64_t>(bv, bn, 0);
                        break;
                    case NL80211_BSS_BEACON_INTERVAL:
                        b.beaconInterval = attrNum<uint16_t>(bv, bn, 0);
                        break;
                    case NL80211_BSS_CAPABILITY:
                        b.capability = attrNum<uint16_t>(bv, bn, 0);
                        break;
                    case NL80211_BSS_INFORMATION_ELEMENTS:
                        infoElems.assign(bv, bv + bn);
                        break;
                    case NL80211_BSS_SIGNAL_MBM: {
                        const int32_t mbm = attrNum<int32_t>(bv, bn, 0);
                        b.rssiDbm = static_cast<int>(std::lround(static_cast<double>(mbm) / 100.0));
                        b.hasRssi = true;
                        b.signalPercent = qualityFromRssi(b.rssiDbm);
                        break;
                    }
                    case NL80211_BSS_SIGNAL_UNSPEC: {
                        const int pct = attrNum<uint8_t>(bv, bn, 0);
                        if (!b.hasRssi && pct > 0) {
                            b.rssiDbm = rssiFromQuality(pct);
                            b.hasRssi = true;
                        }
                        if (pct > 0) b.signalPercent = pct;
                        break;
                    }
                    case NL80211_BSS_STATUS:
                        status = attrNum<uint32_t>(bv, bn, 0);
                        hasStatus = true;
                        break;
                    case NL80211_BSS_SEEN_MS_AGO:
                        b.ageMs = attrNum<uint32_t>(bv, bn, 0);
                        b.hasAge = true;
                        break;
                    case NL80211_BSS_BEACON_IES:
                        beaconElems.assign(bv, bv + bn);
                        break;
                    case NL80211_BSS_FREQUENCY_OFFSET: {
                        const int32_t offsetKhz = attrNum<int32_t>(bv, bn, 0);
                        if (offsetKhz != 0 && b.frequencyMhz > 0) {
                            const int32_t off = offsetKhz / 1000;
                            if (off > 0 || b.frequencyMhz > static_cast<uint32_t>(-off)) {
                                b.frequencyMhz = static_cast<uint32_t>(static_cast<int32_t>(b.frequencyMhz) + off);
                            }
                        }
                        break;
                    }
                    default:
                        break;
                }
            });
            if (infoElems.empty() && !beaconElems.empty()) infoElems = std::move(beaconElems);
            if (!infoElems.empty()) {
                b.ieBlob = std::move(infoElems);
                std::string ieErr;
                decodeIeBlob(b.ieBlob, b.dec, b.ies, &ieErr);
                b.ieDecodeFailed = !ieErr.empty();
                b.ieDecodeError = ieErr;
            }
            if (hasStatus && status == NL80211_BSS_STATUS_ASSOCIATED) b.connected = true;
            deriveBssFields(b);
            if (b.capability & 0x0001) b.bssType = "Infrastructure";
            else if (b.capability & 0x0002) b.bssType = "Ad-hoc (IBSS)";
            out.push_back(std::move(b));
        });
    }
    return true;
}

} // namespace wifi

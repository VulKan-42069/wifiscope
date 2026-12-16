#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/model.h"
#include "platform.h"

namespace wifi {

// Minimal nl80211 generic-netlink client (no libnl dependency).
class LinuxNetlink {
public:
    LinuxNetlink();
    ~LinuxNetlink();
    LinuxNetlink(const LinuxNetlink&) = delete;
    LinuxNetlink& operator=(const LinuxNetlink&) = delete;

    bool open(std::string* err);
    bool resolve(std::string* err);
    bool interfaces(std::vector<InterfaceInfo>& out, std::string* err);
    bool interfaceType(int ifindex, uint32_t& type, std::string* err);
    bool triggerScan(int ifindex, double timeoutSec, std::string* err);
    bool scanDump(int ifindex, std::vector<BssEntry>& out, std::string* err);
    bool setInterfaceType(int ifindex, uint32_t iftype, std::string* err);
    bool setChannel(int ifindex, uint32_t freqMhz, std::string* err);

    int scanGroupId() const { return scanGroupId_; }

private:
    struct GenlMsg {
        uint8_t cmd = 0;
        std::vector<uint8_t> attrs;
    };

    bool sendGenl(uint16_t type, uint16_t flags, uint8_t cmd, uint8_t version,
                  const std::vector<uint8_t>& attrs, uint32_t& seq, std::string* err);
    // Waits for the ACK of `seq`. Returns false on transport/timeout errors.
    // kernelError is 0 for success, otherwise a positive errno value.
    bool waitAck(uint32_t seq, int timeoutMs, int& kernelError, std::string* err);
    bool singleReply(uint32_t seq, GenlMsg& out, int timeoutMs, int& kernelError, std::string* err);
    bool receiveDump(uint32_t seq, std::vector<GenlMsg>& out, int timeoutMs, int& kernelError, std::string* err);
    bool waitScanResults(int timeoutMs, std::string* err);
    bool joinScanGroup(std::string* err);

    int fd_ = -1;
    uint32_t seq_ = 0;
    uint16_t familyId_ = 0;
    int scanGroupId_ = 0;
    bool resolved_ = false;
    bool joined_ = false;
};

} // namespace wifi

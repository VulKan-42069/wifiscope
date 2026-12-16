#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "util.h"

namespace wifi {

// ---------------------------------------------------------------------------
// Raw information element
// ---------------------------------------------------------------------------
struct IeElement {
    uint8_t id = 0;
    bool hasExt = false;
    uint8_t extId = 0;
    uint32_t offset = 0; // byte offset inside the raw IE blob
    std::vector<uint8_t> body; // payload after ID/Length (and after ExtID for ID 255)
};

// ---------------------------------------------------------------------------
// Decoded IEEE 802.11 information elements
// ---------------------------------------------------------------------------
struct TimInfo {
    bool present = false;
    uint8_t dtimCount = 0;
    uint8_t dtimPeriod = 0;
    uint8_t bitmapControl = 0;
};

struct ErpInfo {
    bool present = false;
    uint8_t value = 0;
};

struct BssLoadInfo {
    bool present = false;
    uint16_t stationCount = 0;
    uint8_t channelUtilization = 0;
    uint16_t availableCapacity = 0;
    bool hasAvailableCapacity = true;
};

struct CountryChannel {
    uint8_t firstChannel = 0;
    uint8_t channelCount = 0;
    uint8_t maxPower = 0;
};

struct CountryInfo {
    bool present = false;
    std::string code;
    char environment = ' ';
    std::vector<CountryChannel> channels;
};

struct HtCapabilities {
    bool present = false;
    uint16_t info = 0;
    uint8_t ampdu = 0;
    std::array<uint8_t, 16> mcs{};
    uint16_t extendedCaps = 0;
    uint32_t txBeamforming = 0;
    uint8_t antennaSelection = 0;
};

struct HtOperationInfo {
    bool present = false;
    uint8_t primaryChannel = 0;
    uint16_t info = 0;
};

struct VhtCapabilities {
    bool present = false;
    uint32_t info = 0;
    uint16_t rxMcsMap = 0;
    uint16_t txMcsMap = 0;
    uint16_t rxHighest = 0;
    uint16_t txHighest = 0;
};

struct VhtOperationInfo {
    bool present = false;
    uint8_t width = 0;
    uint8_t centerSeg0 = 0;
    uint8_t centerSeg1 = 0;
    uint16_t basicMcs = 0;
};

struct HeCapabilities {
    bool present = false;
    std::array<uint8_t, 6> mac{};
    std::array<uint8_t, 11> phy{};
    std::vector<uint8_t> mcsNss;
};

struct HeOperationInfo {
    bool present = false;
    std::array<uint8_t, 3> raw{};
    uint8_t bssColor = 0;
    bool partialBssColor = false;
    bool bssColorDisabled = false;
    bool vhtOpInfoPresent = false;
    bool coHostedBss = false;
    bool erSuDisabled = false;
    bool sixGhzOpInfoPresent = false;
    bool twtRequired = false;
    uint8_t defaultPeDuration = 0;
    uint16_t txopRtsThreshold = 0;
    uint16_t basicMcsNss = 0;
};

struct He6GhzOperationInfo {
    bool present = false;
    uint8_t control = 0;
    uint8_t ccfs0 = 0;
    uint8_t ccfs1 = 0;
    uint16_t minRate = 0;
    uint8_t channelWidthCode = 0; // 0=20, 1=40, 2=80, 3=160
    bool duplicateBeacon = false;
    uint8_t regulatoryInfo = 0;
};

struct He6GhzBandCapabilities {
    bool present = false;
    uint16_t raw = 0;
};

struct WmmInfo {
    bool present = false;
    uint8_t qosInfo = 0;
    uint8_t reserved = 0;
};

struct InterworkingInfo {
    bool present = false;
    uint8_t accessNetworkType = 0;
    bool internet = false;
    bool asra = false;
    bool esr = false;
    bool uesa = false;
    bool hasVenue = false;
    uint8_t venueGroup = 0;
    uint8_t venueType = 0;
    bool hasHessid = false;
    Mac hessid{};
};

struct SecurityInfo {
    bool privacyBit = false;

    // RSN (Element 48)
    bool rsn = false;
    uint32_t groupCipher = 0;
    std::vector<uint32_t> pairwiseCiphers;
    std::vector<uint32_t> akms;
    uint16_t rsnCapabilities = 0;
    uint32_t mgmtGroupCipher = 0;

    // WPA (Vendor IE 00:50:F2:01)
    bool wpa = false;
    uint16_t wpaVersion = 0;
    uint32_t wpaGroupCipher = 0;
    std::vector<uint32_t> wpaPairwise;
    std::vector<uint32_t> wpaAkms;

    // WPS (Vendor IE 00:50:F2:04)
    bool wps = false;
    bool wpsLocked = false;
    bool wpsSelectedRegistrar = false;
    uint16_t wpsConfigMethods = 0;
    uint16_t wpsSelectedConfigMethods = 0;
    uint8_t wpsRfBands = 0;
    std::string wpsVersion;
    std::string wpsState;
    std::string wpsDeviceName;
    std::string wpsManufacturer;
    std::string wpsModelName;
    std::string wpsModelNumber;
    std::string wpsSerialNumber;
    std::string wpsUuidE;
    bool hasWpsPrimaryDeviceType = false;
    std::array<uint8_t, 8> wpsPrimaryDeviceType{};

    // WMM (Vendor IE 00:50:F2:02)
    bool wmm = false;
    WmmInfo wmmInfo;

    // RSN Capabilities: bit 6 = MFP Required, bit 7 = MFP Capable.
    bool mfpr() const { return (rsnCapabilities & (1u << 6)) != 0; }
    bool mfpc() const { return (rsnCapabilities & (1u << 7)) != 0; }
    bool preAuth() const { return (rsnCapabilities & 1u) != 0; }
    uint8_t ptksaReplayCounter() const { return static_cast<uint8_t>((rsnCapabilities >> 1) & 0x3); }
    uint8_t gtksaReplayCounter() const { return static_cast<uint8_t>((rsnCapabilities >> 3) & 0x3); }
    bool peerKeyEnabled() const { return ((rsnCapabilities >> 9) & 1u) != 0; }
    bool ocvc() const { return ((rsnCapabilities >> 10) & 1u) != 0; }
};

// A parsed rate set (elements 1 / 50), both in Mbps.
struct RateSet {
    std::vector<double> supported;
    std::vector<double> basic;
};

struct DecodedIe {
    // Element 0
    bool ssidSeen = false;
    std::vector<uint8_t> ssid;
    bool ssidEmpty = false;

    RateSet rates;
    SecurityInfo sec;

    // Element 3 / 5 / 42 / 11 / 7 / 32
    bool hasDsParam = false;
    uint8_t dsChannel = 0;
    TimInfo tim;
    ErpInfo erp;
    BssLoadInfo load;
    CountryInfo country;
    bool hasPowerConstraint = false;
    uint8_t powerConstraint = 0;

    // Elements 45 / 61 / 191 / 192 / 255
    HtCapabilities ht;
    HtOperationInfo htOp;
    VhtCapabilities vht;
    VhtOperationInfo vhtOp;
    HeCapabilities he;
    HeOperationInfo heOp;
    He6GhzOperationInfo he6gOp;
    He6GhzBandCapabilities he6gBandCap;

    // Element 107, 127, 70, 244, 54, 59
    InterworkingInfo interworking;
    bool hasExtendedCaps = false;
    std::vector<uint8_t> extendedCaps;
    bool hasRmEnabledCaps = false;
    std::vector<uint8_t> rmEnabledCaps;
    bool hasRsnx = false;
    std::vector<uint8_t> rsnx;
    bool hasMobilityDomain = false;
    std::array<uint8_t, 3> mobilityDomain{};
    bool hasSupportedOperatingClasses = false;
    std::vector<uint8_t> supportedOperatingClasses;
    bool hasRoamingConsortium = false;
    std::vector<uint8_t> roamingConsortium;
};

// ---------------------------------------------------------------------------
// A Basic Service Set as merged from OS scan results and/or monitor mode
// ---------------------------------------------------------------------------
struct ClientObservation {
    Mac mac{};
    uint32_t frames = 0;
    double lastSeenSec = 0.0;
};

struct BssEntry {
    std::vector<uint8_t> ssid;
    bool hiddenSsid = false;
    bool ssidRevealed = false; // Hidden SSID learned through passive monitoring
    Mac bssid{};
    bool hasBssid = false;
    uint32_t frequencyMhz = 0;
    int channel = 0;
    int band = 0;       // 2, 5, 6 or 0
    int widthMhz = 0;   // 20, 40, 80, 160 or 0 (unknown)
    bool width80p80 = false;
    uint32_t centerFreqMhz = 0;
    uint32_t centerFreqSeg1Mhz = 0; // second segment for 80+80 / 160 MHz

    std::string phy; // e.g. "802.11ax"; OS value or inferred from IEs
    bool phyFromOs = false;
    int osPhyType = 0;

    int rssiDbm = 0;
    bool hasRssi = false;
    int signalPercent = -1;
    int linkQuality = -1;

    uint16_t beaconInterval = 0;
    uint64_t tsf = 0;
    uint16_t capability = 0;
    uint64_t ageMs = 0;
    bool hasAge = false;
    std::vector<uint16_t> osRateSet; // WLAN_RATE_SET, units of 500 kbps

    // Provenance
    bool fromScan = true;
    bool fromMonitor = false;
    bool monitorUpdated = false;
    uint32_t beaconsSeen = 0;
    uint32_t probeResponsesSeen = 0;
    double monitorLastSeenSec = -1.0; // seconds since monitor start; -1 = unknown
    bool hasMonitorSignal = false;
    int monitorSignalMin = 0;
    int monitorSignalMax = 0;
    std::vector<ClientObservation> clients;

    // OS-side extras
    std::string bssType;
    bool availableListed = false;
    bool connected = false;
    bool hasProfile = false;
    bool connectable = true;
    std::string profileName;
    bool securityEnabledOs = false;
    std::string osAuth;
    std::string osCipher;
    uint32_t osFlags = 0;

    // Raw IEs + decode
    std::vector<uint8_t> ieBlob;
    std::vector<IeElement> ies;
    DecodedIe dec;
    bool ieDecodeFailed = false;
    std::string ieDecodeError;

    bool hasDisplaySsid() const { return !isEmptySsid(ssid); }
    std::string displaySsid() const { return formatSsid(ssid); }
};

} // namespace wifi

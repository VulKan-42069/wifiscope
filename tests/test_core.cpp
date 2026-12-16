#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "core/frames.h"
#include "core/ie_parser.h"
#include "core/json_export.h"
#include "core/monitor_engine.h"
#include "core/oui.h"
#include "core/util.h"

using namespace wifi;

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond)                                                                     \
    do {                                                                                \
        ++g_checks;                                                                     \
        if (!(cond)) {                                                                  \
            ++g_failures;                                                               \
            std::cerr << "  FAIL " << __FILE__ << ":" << __LINE__ << "  " #cond << "\n"; \
        }                                                                               \
    } while (0)

#define CHECK_CONTAINS(haystack, needle)                                                       \
    do {                                                                                       \
        ++g_checks;                                                                            \
        if (std::string(haystack).find(needle) == std::string::npos) {                         \
            ++g_failures;                                                                      \
            std::cerr << "  FAIL " << __FILE__ << ":" << __LINE__ << "  missing \"" << needle \
                      << "\" in \"" << haystack << "\"\n";                                     \
        }                                                                                      \
    } while (0)

void putU16Le(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(static_cast<uint8_t>(x & 0xFF));
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFF));
}

void putU32Le(std::vector<uint8_t>& v, uint32_t x) {
    for (int i = 0; i < 4; ++i) v.push_back(static_cast<uint8_t>((x >> (8 * i)) & 0xFF));
}

void putU64Le(std::vector<uint8_t>& v, uint64_t x) {
    for (int i = 0; i < 8; ++i) v.push_back(static_cast<uint8_t>((x >> (8 * i)) & 0xFF));
}

void putU16Be(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFF));
    v.push_back(static_cast<uint8_t>(x & 0xFF));
}

void putSuite(std::vector<uint8_t>& v, uint32_t suite) {
    v.push_back(static_cast<uint8_t>((suite >> 24) & 0xFF));
    v.push_back(static_cast<uint8_t>((suite >> 16) & 0xFF));
    v.push_back(static_cast<uint8_t>((suite >> 8) & 0xFF));
    v.push_back(static_cast<uint8_t>(suite & 0xFF));
}

void addIe(std::vector<uint8_t>& blob, uint8_t id, const std::vector<uint8_t>& body) {
    blob.push_back(id);
    blob.push_back(static_cast<uint8_t>(body.size()));
    blob.insert(blob.end(), body.begin(), body.end());
}

void addExtIe(std::vector<uint8_t>& blob, uint8_t extId, const std::vector<uint8_t>& body) {
    std::vector<uint8_t> b;
    b.push_back(extId);
    b.insert(b.end(), body.begin(), body.end());
    addIe(blob, 255, b);
}

std::vector<uint8_t> rsnBody(uint16_t caps, uint32_t group, const std::vector<uint32_t>& pairwise,
                             const std::vector<uint32_t>& akms, bool withMgmt, uint32_t mgmtGroup) {
    std::vector<uint8_t> b;
    putU16Le(b, 1);
    putSuite(b, group);
    putU16Le(b, static_cast<uint16_t>(pairwise.size()));
    for (uint32_t s : pairwise) putSuite(b, s);
    putU16Le(b, static_cast<uint16_t>(akms.size()));
    for (uint32_t s : akms) putSuite(b, s);
    putU16Le(b, caps);
    if (withMgmt) putSuite(b, mgmtGroup);
    return b;
}

void wpsTlv(std::vector<uint8_t>& v, uint16_t type, const std::vector<uint8_t>& value) {
    putU16Be(v, type);
    putU16Be(v, static_cast<uint16_t>(value.size()));
    v.insert(v.end(), value.begin(), value.end());
}

std::vector<uint8_t> wpsBody() {
    std::vector<uint8_t> b = {0x00, 0x50, 0xF2, 0x04};
    wpsTlv(b, 0x104A, {0x20});                                       // version 2.0
    wpsTlv(b, 0x1044, {0x02});                                       // configured
    wpsTlv(b, 0x1057, {0x00});                                       // not locked
    wpsTlv(b, 0x1008, {0x04, 0x80});                                 // physical PushButton
    wpsTlv(b, 0x1011, std::vector<uint8_t>{'L', 'a', 'b', ' ', 'A', 'P'});
    wpsTlv(b, 0x1021, std::vector<uint8_t>{'A', 'c', 'm', 'e'});
    wpsTlv(b, 0x1023, std::vector<uint8_t>{'X', '1'});
    wpsTlv(b, 0x1024, std::vector<uint8_t>{'v', '2'});
    return b;
}

std::vector<uint8_t> htCapBody() {
    std::vector<uint8_t> b;
    putU16Le(b, 0x01E3); // LDPC, 20/40, SGI20, SGI40, TX STBC, RX STBC 1
    b.push_back(0x03);   // A-MPDU parameters
    const uint8_t mcs[16] = {0xFF, 0xFF, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}; // 2 streams, MCS 0-15
    b.insert(b.end(), mcs, mcs + 16);
    putU16Le(b, 0); // extended capabilities
    putU32Le(b, 0); // TX beamforming
    b.push_back(0); // antenna selection
    return b;
}

std::vector<uint8_t> heCapBody() {
    std::vector<uint8_t> b;
    const uint8_t mac[6] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    const uint8_t phy[11] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    const uint8_t mcs[4] = {0xFA, 0xFF, 0xFA, 0xFF};
    b.insert(b.end(), mac, mac + 6);
    b.insert(b.end(), phy, phy + 11);
    b.insert(b.end(), mcs, mcs + 4);
    return b;
}

std::vector<uint8_t> heOpBody6G() {
    std::vector<uint8_t> b;
    b.push_back(0x00);
    b.push_back(0x00);
    b.push_back(0x02); // 6 GHz operation info present (bit 17)
    b.push_back(0x05); // BSS color 5
    b.push_back(0x01); // basic HE-MCS/NSS
    b.push_back(0x02);
    b.push_back(0x02); // 6 GHz control: width code 2 = 80 MHz
    b.push_back(37);   // CCFS0 -> center 6135 MHz
    b.push_back(0);    // CCFS1
    b.push_back(0x70); // min rate (little endian 0x1770 = 6000)
    b.push_back(0x17);
    return b;
}

std::vector<uint8_t> fullIeBlob() {
    std::vector<uint8_t> blob;
    addIe(blob, 0, std::vector<uint8_t>{'L', 'a', 'b', 'N', 'e', 't', '-', '6', 'E'});
    addIe(blob, 1, {0x82, 0x84, 0x8B, 0x96});
    addIe(blob, 50, {0x0C, 0x12, 0x18, 0x24, 0x30, 0x48, 0x60, 0x6C});
    addIe(blob, 3, {37});
    addIe(blob, 45, htCapBody());
    addIe(blob, 61, {37, 0x00, 0x00});
    addExtIe(blob, 35, heCapBody());
    addExtIe(blob, 36, heOpBody6G());
    addIe(blob, 48, rsnBody(0x00C0, 0x000FAC04, {0x000FAC04}, {0x000FAC08}, false, 0));
    addIe(blob, 11, {0x07, 0x00, 0x0C, 0x34, 0x12});
    addIe(blob, 7, {'U', 'S', ' ', 1, 11, 30});
    addIe(blob, 221, wpsBody());
    return blob;
}

// ---------------------------------------------------------------------------
void testUtils() {
    std::cout << "[test] utilities\n";
    CHECK(channelFromFrequency(2412) == 1);
    CHECK(channelFromFrequency(2437) == 6);
    CHECK(channelFromFrequency(2484) == 14);
    CHECK(channelFromFrequency(5180) == 36);
    CHECK(channelFromFrequency(5745) == 149);
    CHECK(channelFromFrequency(5955) == 1);
    CHECK(channelFromFrequency(6135) == 37);
    CHECK(channelFromFrequency(7115) == 233);
    CHECK(bandFromFrequency(2437) == 2);
    CHECK(bandFromFrequency(5180) == 5);
    CHECK(bandFromFrequency(6135) == 6);
    CHECK(frequencyFromChannel(2, 6) == 2437);
    CHECK(frequencyFromChannel(5, 36) == 5180);
    CHECK(frequencyFromChannel(6, 37) == 6135);
    CHECK(qualityFromRssi(-45) == 100);
    CHECK(qualityFromRssi(-75) == 50);
    CHECK(qualityFromRssi(-100) == 0);

    Mac mac{};
    CHECK(macFromString("D4:01:68:00:00:A8", mac));
    CHECK(macToString(mac) == "D4:01:68:00:00:A8");
    CHECK(!macFromString("D4:01:68:00:00", mac));
    CHECK(isMulticastMac(Mac{0x01, 0, 0, 0, 0, 0}));
    CHECK(!isMulticastMac(Mac{0x02, 0, 0, 0, 0, 0}));

    const std::vector<uint8_t> injected = {'B', 'a', 'd', 0x1B, '[', '2', 'J', 0x07};
    const std::string clean = sanitizeBytes(injected.data(), injected.size());
    CHECK(clean.find('\x1b') == std::string::npos);
    CHECK_CONTAINS(clean, "\\x1B[2J");
    CHECK_CONTAINS(clean, "\\x07");
    const std::string utf8 = "Caf\xC3\xA9";
    CHECK(sanitizeString(utf8) == utf8);
    CHECK(displayWidth(utf8) == 4);
    CHECK(formatSsid({}) == "<Hidden>");
    CHECK(formatSsid(std::vector<uint8_t>(32, 0)) == "<Hidden>");
    CHECK(truncateWidth("abcdefghij", 6, "...") == "abc...");
    CHECK(truncateWidth("short", 10) == "short");
    CHECK(padRight("ab", 5) == "ab   ");

    const auto args = splitArgs("monitor --time 30 --device \"Wi-Fi Adapter\"");
    CHECK(args.size() == 5);
    CHECK(args[4] == "Wi-Fi Adapter");
    long long n = 0;
    CHECK(parseLong("0x10", n) && n == 16);
    double d = 0;
    CHECK(parseDoubleStrict("12.5", d) && d == 12.5);
    CHECK(!parseDoubleStrict("12x", d));

    CHECK(vendorForMac(Mac{0x00, 0x00, 0x01, 0, 0, 0}).find("Xerox") != std::string::npos);
    CHECK(vendorForMac(Mac{0x02, 0, 0, 0, 0, 0}) == "Locally administered");
    CHECK(vendorForMac(Mac{0x01, 0, 0, 0, 0, 0}) == "Multicast");

    // Windows drivers disagree on WLAN_RATE_SET units/flags; both conventions normalize.
    const OsRateSetView altUnits = interpretOsRateSet({0x4006, 0x0009, 0x400C, 0x0012, 0x4018, 0x0024, 0x0030, 0x0036});
    CHECK(altUnits.alternateConvention);
    CHECK(altUnits.supported.size() == 8);
    CHECK(altUnits.supported.front() == 6.0 && altUnits.supported.back() == 54.0);
    CHECK(altUnits.basic.size() == 3 && altUnits.basic[0] == 6.0 && altUnits.basic[2] == 24.0);
    const OsRateSetView docUnits = interpretOsRateSet({0x800C, 0x0012, 0x8018});
    CHECK(!docUnits.alternateConvention);
    CHECK(docUnits.supported.size() == 3 && docUnits.supported[0] == 6.0 && docUnits.supported[2] == 12.0);
    CHECK(docUnits.basic.size() == 2 && docUnits.basic[1] == 12.0);
}

void testSecurityDecode() {
    std::cout << "[test] RSN/WPA2+WPA3 transition + PMF\n";
    std::vector<uint8_t> blob;
    addIe(blob, 48, rsnBody(0x00C0, 0x000FAC04, {0x000FAC04}, {0x000FAC02, 0x000FAC08}, true, 0x000FAC06));
    DecodedIe dec;
    std::vector<IeElement> elements;
    std::string err;
    decodeIeBlob(blob, dec, elements, &err);
    CHECK(err.empty());
    CHECK(dec.sec.rsn);
    CHECK(dec.sec.groupCipher == 0x000FAC04u);
    CHECK(dec.sec.pairwiseCiphers.size() == 1 && dec.sec.pairwiseCiphers[0] == 0x000FAC04u);
    CHECK(dec.sec.akms.size() == 2 && dec.sec.akms[0] == 0x000FAC02u && dec.sec.akms[1] == 0x000FAC08u);
    CHECK(dec.sec.mfpr());
    CHECK(dec.sec.mfpc());
    CHECK(dec.sec.mgmtGroupCipher == 0x000FAC06u);
    CHECK(securityClass(dec.sec, true) == "WPA2/WPA3-Personal");
    const std::string summary = securitySummary(dec.sec, true);
    CHECK_CONTAINS(summary, "CCMP-128");
    CHECK_CONTAINS(summary, "PMF required");
    CHECK(securityClass(SecurityInfo{}, true) == "WEP / legacy privacy");
    CHECK(securityClass(SecurityInfo{}, false) == "Open");
    CHECK(cipherSuiteName(0x000FAC04) == "CCMP-128");
    CHECK(akmSuiteName(0x000FAC08) == "SAE");
    CHECK(akmSuiteName(0x000FAC0C) == "802.1X-Suite-B-192");
    CHECK_CONTAINS(suiteOuiString(0x000FAC08), "00:0F:AC");

    // RSN IE with a zero PMKID Count before the group management cipher suite
    // (seen in the wild from Ralink/MediaTek APs).
    std::vector<uint8_t> pmkidBlob;
    std::vector<uint8_t> rsnWithPmkid = rsnBody(0x0080, 0x000FAC04, {0x000FAC04}, {0x000FAC02, 0x000FAC08}, false, 0);
    rsnWithPmkid.push_back(0x00);
    rsnWithPmkid.push_back(0x00);
    putSuite(rsnWithPmkid, 0x000FAC06);
    addIe(pmkidBlob, 48, rsnWithPmkid);
    DecodedIe dec2;
    std::vector<IeElement> elements2;
    std::string err2;
    decodeIeBlob(pmkidBlob, dec2, elements2, &err2);
    CHECK(err2.empty());
    CHECK(dec2.sec.rsn);
    CHECK(dec2.sec.mgmtGroupCipher == 0x000FAC06u);
}

void testIeBlob() {
    std::cout << "[test] full beacon IE decode + derivation\n";
    const std::vector<uint8_t> blob = fullIeBlob();
    BssEntry b;
    b.bssid = Mac{0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
    b.hasBssid = true;
    b.frequencyMhz = 6135;
    b.capability = 0x0431; // ESS, privacy, short preamble, short slot
    b.ieBlob = blob;
    std::string err;
    decodeIeBlob(b.ieBlob, b.dec, b.ies, &err);
    CHECK(err.empty());
    deriveBssFields(b);

    CHECK(b.displaySsid() == "LabNet-6E");
    CHECK(!b.hiddenSsid);
    CHECK(b.band == 6);
    CHECK(b.channel == 37);
    CHECK(b.widthMhz == 80);
    CHECK(!b.width80p80);
    CHECK(b.centerFreqMhz == 6135);
    CHECK(b.phy == "802.11ax");
    CHECK(phyFullLabel(b) == "802.11ax (Wi-Fi 6E)");
    CHECK(widthLabel(b) == "80 MHz");

    CHECK(b.dec.rates.supported.size() == 12);
    CHECK(b.dec.rates.supported.front() == 1.0);
    CHECK(b.dec.rates.supported.back() == 54.0);
    CHECK(b.dec.rates.basic.size() == 4);

    CHECK(b.dec.sec.rsn);
    CHECK(securityClass(b.dec.sec, true) == "WPA3-Personal");
    CHECK_CONTAINS(securitySummary(b.dec.sec, true), "CCMP-128");
    CHECK_CONTAINS(securitySummary(b.dec.sec, true), "PMF required");
    CHECK(b.dec.sec.wps);
    CHECK(b.dec.sec.wpsVersion == "2.0");
    CHECK(b.dec.sec.wpsState == "Configured");
    CHECK(!b.dec.sec.wpsLocked);
    CHECK(b.dec.sec.wpsDeviceName == "Lab AP");
    CHECK(b.dec.sec.wpsManufacturer == "Acme");
    CHECK(b.dec.sec.wpsModelName == "X1");
    CHECK(b.dec.sec.wpsModelNumber == "v2");
    CHECK(b.dec.sec.wpsConfigMethods == 0x0480);
    CHECK_CONTAINS(wpsConfigMethodsString(b.dec.sec.wpsConfigMethods), "PushButton");
    CHECK_CONTAINS(wpsSummary(b.dec.sec), "WPS 2.0");

    CHECK(b.dec.load.present);
    CHECK(b.dec.load.stationCount == 7);
    CHECK(b.dec.load.channelUtilization == 12);
    CHECK(b.dec.load.availableCapacity == 0x1234);
    CHECK(b.dec.country.present);
    CHECK(b.dec.country.code == "US");
    CHECK(b.dec.country.channels.size() == 1);
    CHECK(b.dec.country.channels[0].firstChannel == 1);
    CHECK(b.dec.country.channels[0].channelCount == 11);
    CHECK(b.dec.country.channels[0].maxPower == 30);

    CHECK(b.dec.ht.present);
    CHECK((b.dec.ht.info & 0x0001) != 0);
    CHECK_CONTAINS(htCapabilitySummary(b.dec.ht), "2 RX streams, MCS 0-15");
    CHECK(b.dec.htOp.present);
    CHECK(b.dec.he.present);
    CHECK(b.dec.heOp.present);
    CHECK(b.dec.heOp.sixGhzOpInfoPresent);
    CHECK(b.dec.heOp.bssColor == 5);
    CHECK(b.dec.he6gOp.present);
    CHECK(b.dec.he6gOp.channelWidthCode == 2);
    CHECK(b.dec.he6gOp.ccfs0 == 37);
    CHECK_CONTAINS(heOperationSummary(b.dec.heOp, b.dec.he6gOp), "width 80 MHz");
    CHECK_CONTAINS(capabilityFlags(b.capability), "ESS");
    CHECK_CONTAINS(capabilityFlags(b.capability), "Privacy");
    CHECK_CONTAINS(capabilityFlags(b.capability), "Short Slot Time");

    CHECK(b.ies.size() == 12);
    CHECK(ieName(b.ies[0]) == "SSID");
    CHECK(ieSummary(b.ies[0]) == "LabNet-6E");
    CHECK(ieName(b.ies[6]) == "Extension: HE Capabilities");
    CHECK(ieName(b.ies[7]) == "Extension: HE Operation");
    CHECK(ieName(b.ies[11]) == "Vendor Specific");
    CHECK_CONTAINS(ieSummary(b.ies[11]), "WPS 2.0");
    CHECK_CONTAINS(ieSummary(b.ies[8]), "WPA3-Personal");
    CHECK_CONTAINS(ieSummary(b.ies[6]), "HE MAC capabilities");
}

void testMalformed() {
    std::cout << "[test] malformed input safety\n";
    {
        std::vector<uint8_t> blob = {0x00, 0x05, 'a', 'b'}; // SSID says 5 bytes, only 2 present
        DecodedIe dec;
        std::vector<IeElement> elements;
        std::string err;
        decodeIeBlob(blob, dec, elements, &err);
        CHECK(!err.empty());
        CHECK(dec.ssidSeen == false);
    }
    {
        std::vector<uint8_t> blob;
        addIe(blob, 48, {0x01, 0x00, 0x00, 0x0F}); // truncated RSN after version
        DecodedIe dec;
        std::vector<IeElement> elements;
        std::string err;
        decodeIeBlob(blob, dec, elements, &err);
        CHECK(!err.empty());
        CHECK(!dec.sec.rsn);
    }
    {
        std::vector<uint8_t> blob = {0xFF, 0x00}; // extension IE with zero length
        DecodedIe dec;
        std::vector<IeElement> elements;
        std::string err;
        decodeIeBlob(blob, dec, elements, &err);
        CHECK(!err.empty());
    }
    {
        std::vector<uint8_t> blob = {0x00, 0x01, 'x', 0xAB}; // trailing byte
        DecodedIe dec;
        std::vector<IeElement> elements;
        std::string err;
        decodeIeBlob(blob, dec, elements, &err);
        CHECK(!err.empty());
    }
}

std::vector<uint8_t> makeRadiotap(uint32_t freq, int signal, uint8_t flags) {
    std::vector<uint8_t> rt;
    rt.push_back(0); // version
    rt.push_back(0); // pad
    putU16Le(rt, 24); // header length
    const uint32_t present = (1u << 0) | (1u << 1) | (1u << 3) | (1u << 5) | (1u << 11);
    putU32Le(rt, present);
    putU64Le(rt, 0x1122334455667788ULL); // TSFT
    rt.push_back(flags);
    rt.push_back(0); // rate
    rt.push_back(static_cast<uint8_t>(freq & 0xFF));
    rt.push_back(static_cast<uint8_t>((freq >> 8) & 0xFF));
    rt.push_back(0);
    rt.push_back(0); // channel flags
    rt.push_back(static_cast<uint8_t>(static_cast<int8_t>(signal)));
    rt.push_back(1); // antenna
    return rt;
}

std::vector<uint8_t> makeMgmtHeader(uint8_t subtype, const Mac& a1, const Mac& a2, const Mac& a3) {
    std::vector<uint8_t> f;
    const uint16_t fc = static_cast<uint16_t>(subtype << 4); // type 0 management
    putU16Le(f, fc);
    putU16Le(f, 0); // duration
    f.insert(f.end(), a1.begin(), a1.end());
    f.insert(f.end(), a2.begin(), a2.end());
    f.insert(f.end(), a3.begin(), a3.end());
    putU16Le(f, 0); // sequence control
    return f;
}

std::vector<uint8_t> makeBeaconLike(uint8_t subtype, const Mac& ap, const Mac& da, const std::vector<uint8_t>& ies) {
    std::vector<uint8_t> f = makeMgmtHeader(subtype, da, ap, ap);
    putU64Le(f, 123456789ULL); // timestamp
    putU16Le(f, 100);          // beacon interval
    putU16Le(f, 0x0431);       // capability
    f.insert(f.end(), ies.begin(), ies.end());
    return f;
}

std::vector<uint8_t> makeProbeRequest(const Mac& client, const std::vector<uint8_t>& ies) {
    const Mac bcast{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    std::vector<uint8_t> f = makeMgmtHeader(4, bcast, client, bcast);
    f.insert(f.end(), ies.begin(), ies.end());
    return f;
}

std::vector<uint8_t> makeDataToAp(const Mac& bssid, const Mac& client, const Mac& dest) {
    std::vector<uint8_t> f;
    putU16Le(f, 0x0108); // type=data(2), subtype=0, ToDS=1
    putU16Le(f, 0);
    f.insert(f.end(), bssid.begin(), bssid.end());
    f.insert(f.end(), client.begin(), client.end());
    f.insert(f.end(), dest.begin(), dest.end());
    putU16Le(f, 0);
    return f;
}

std::vector<uint8_t> rsnWpa2Body() {
    return rsnBody(0x0080, 0x000FAC04, {0x000FAC04}, {0x000FAC02}, false, 0);
}

void testRadiotapParse() {
    std::cout << "[test] radiotap parser\n";
    const std::vector<uint8_t> rt = makeRadiotap(5180, -55, 0x10);
    RadiotapInfo info;
    CHECK(parseRadiotap(rt.data(), rt.size(), info));
    CHECK(info.headerLength == 24);
    CHECK(info.hasFreq && info.freqMhz == 5180);
    CHECK(info.hasSignal && info.signalDbm == -55);
    CHECK(info.fcsAtEnd);
    CHECK(!info.badFcs);
    CHECK(info.hasAntenna && info.antenna == 1);

    std::vector<uint8_t> bad = makeRadiotap(2437, -70, 0x50);
    RadiotapInfo badInfo;
    CHECK(parseRadiotap(bad.data(), bad.size(), badInfo));
    CHECK(badInfo.badFcs);
    CHECK(badInfo.fcsAtEnd);

    std::vector<uint8_t> tooShort = {0, 0, 8, 0, 0, 0, 0, 0};
    RadiotapInfo shortInfo;
    CHECK(!parseRadiotap(tooShort.data(), 4, shortInfo));
    CHECK(parseRadiotap(tooShort.data(), tooShort.size(), shortInfo));
}

void testMonitorEngine() {
    std::cout << "[test] 802.11 frame parsing + monitor engine\n";
    const Mac ap{0xAA, 0xBB, 0xCC, 0x11, 0x22, 0x33};
    const Mac hiddenAp{0x12, 0x22, 0x33, 0x44, 0x55, 0x66};
    const Mac bcast{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const Mac client{0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB};

    // 1) Beacon "HiddenLab" on 5 GHz channel 36 via radiotap with an FCS.
    std::vector<uint8_t> ies;
    addIe(ies, 0, std::vector<uint8_t>{'H', 'i', 'd', 'd', 'e', 'n', 'L', 'a', 'b'});
    addIe(ies, 3, {36});
    addIe(ies, 1, {0x82, 0x84, 0x8B, 0x96, 0x0C, 0x12, 0x18, 0x24});
    addIe(ies, 48, rsnWpa2Body());
    addIe(ies, 45, htCapBody());
    addIe(ies, 61, {36, 0x04, 0x00}); // primary 36, 40 MHz bit
    std::vector<uint8_t> beacon = makeBeaconLike(8, ap, bcast, ies);
    std::vector<uint8_t> radiotap = makeRadiotap(5180, -52, 0x10);
    radiotap.insert(radiotap.end(), beacon.begin(), beacon.end());
    radiotap.insert(radiotap.end(), {0xDE, 0xAD, 0xBE, 0xEF}); // FCS, must be stripped

    MonitorEngine engine;
    std::vector<std::string> events;
    engine.setEventCallback([&](const std::string& ev) { events.push_back(ev); });
    engine.feedRadiotap(radiotap.data(), radiotap.size());
    {
        auto entries = engine.entries();
        CHECK(entries.size() == 1);
        if (!entries.empty()) {
            const BssEntry& e = entries.front();
            CHECK(e.displaySsid() == "HiddenLab");
            CHECK(e.bssid == ap);
            CHECK(e.band == 5 && e.channel == 36);
            CHECK(e.widthMhz == 40);
            CHECK(e.centerFreqMhz == 5180);
            CHECK(e.phy == "802.11n");
            CHECK(e.hasRssi && e.rssiDbm == -52);
            CHECK(e.beaconsSeen == 1);
            CHECK(e.fromMonitor && !e.fromScan);
            CHECK(securityClass(e.dec.sec, true) == "WPA2-Personal");
            CHECK(!e.dec.sec.mfpr());
        }
    }
    auto summary = engine.summary();
    CHECK(summary.totalFrames == 1);
    CHECK(summary.beacons == 1);
    CHECK(summary.framesPerFreq.count(5180) == 1);
    CHECK(events.size() == 1 && events[0].find("NEW BSS") == 0);

    // 2) Hidden SSID beacon (empty SSID) on 2.4 GHz channel 6.
    std::vector<uint8_t> hiddenIes;
    addIe(hiddenIes, 0, {});
    addIe(hiddenIes, 3, {6});
    addIe(hiddenIes, 1, {0x82, 0x84, 0x8B, 0x96, 0x0C, 0x12, 0x18, 0x24});
    std::vector<uint8_t> hiddenBeacon = makeBeaconLike(8, hiddenAp, bcast, hiddenIes);
    engine.feedFrame(hiddenBeacon.data(), hiddenBeacon.size(), -70, true, 2437, false);
    {
        auto entries = engine.entries();
        CHECK(entries.size() == 2);
        bool foundHidden = false;
        for (const auto& e : entries) {
            if (e.bssid == hiddenAp) {
                foundHidden = true;
                CHECK(e.hiddenSsid);
                CHECK(e.displaySsid() == "<Hidden>");
            }
        }
        CHECK(foundHidden);
    }

    // 3) Probe response from the hidden AP reveals the SSID.
    std::vector<uint8_t> revealIes;
    addIe(revealIes, 0, std::vector<uint8_t>{'R', 'e', 'v', 'e', 'a', 'l', 'e', 'd', 'N', 'e', 't'});
    addIe(revealIes, 3, {6});
    addIe(revealIes, 1, {0x82, 0x84, 0x8B, 0x96, 0x0C, 0x12, 0x18, 0x24});
    std::vector<uint8_t> probeResp = makeBeaconLike(5, hiddenAp, client, revealIes);
    engine.feedFrame(probeResp.data(), probeResp.size(), -68, true, 2437, false);
    {
        auto entries = engine.entries();
        bool revealed = false;
        for (const auto& e : entries) {
            if (e.bssid == hiddenAp) {
                revealed = true;
                CHECK(e.displaySsid() == "RevealedNet");
                CHECK(e.ssidRevealed);
                CHECK(!e.hiddenSsid);
                CHECK(e.probeResponsesSeen == 1);
            }
        }
        CHECK(revealed);
    }

    // 4) Probe request from a client for "CafeGuest".
    std::vector<uint8_t> probeIes;
    addIe(probeIes, 0, std::vector<uint8_t>{'C', 'a', 'f', 'e', 'G', 'u', 'e', 's', 't'});
    addIe(probeIes, 1, {0x82, 0x84, 0x8B, 0x96});
    std::vector<uint8_t> probeReq = makeProbeRequest(client, probeIes);
    engine.feedFrame(probeReq.data(), probeReq.size(), -71, true, 2437, false);

    // 5) Data frame from the client to the revealed AP.
    std::vector<uint8_t> data = makeDataToAp(hiddenAp, client, ap);
    engine.feedFrame(data.data(), data.size(), -69, true, 2437, false);

    summary = engine.summary();
    CHECK(summary.totalFrames == 5);
    CHECK(summary.beacons == 2);
    CHECK(summary.probeResponses == 1);
    CHECK(summary.probeRequests == 1);
    CHECK(summary.dataFrames == 1);
    CHECK(summary.probers.size() == 1);
    if (!summary.probers.empty()) {
        CHECK(summary.probers[0].mac == client);
        CHECK(summary.probers[0].ssid == "CafeGuest");
        CHECK(summary.probers[0].count == 1);
    }
    CHECK(!summary.probedSsidCounts.empty());
    CHECK(summary.framesPerFreq[2437] == 4);

    bool sawClient = false;
    for (const auto& e : engine.entries()) {
        if (e.bssid == hiddenAp) {
            CHECK(e.clients.size() == 1);
            if (!e.clients.empty()) {
                CHECK(e.clients[0].mac == client);
                CHECK(e.clients[0].frames == 1);
                sawClient = true;
            }
        }
    }
    CHECK(sawClient);

    bool sawRevealEvent = false;
    bool sawProbeEvent = false;
    bool sawClientEvent = false;
    for (const auto& ev : events) {
        if (ev.rfind("SSID REVEALED", 0) == 0) sawRevealEvent = true;
        if (ev.rfind("PROBE REQUEST", 0) == 0) sawProbeEvent = true;
        if (ev.rfind("CLIENT", 0) == 0) sawClientEvent = true;
    }
    CHECK(sawRevealEvent);
    CHECK(sawProbeEvent);
    CHECK(sawClientEvent);
}

void testExport() {
    std::cout << "[test] JSON / CSV export\n";
    BssEntry b;
    b.ssid = {'L', 'a', 'b', 'N', 'e', 't', '-', '6', 'E'};
    b.bssid = Mac{0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
    b.hasBssid = true;
    b.frequencyMhz = 6135;
    b.capability = 0x0431;
    b.ieBlob = fullIeBlob();
    std::string err;
    decodeIeBlob(b.ieBlob, b.dec, b.ies, &err);
    deriveBssFields(b);
    b.hasRssi = true;
    b.rssiDbm = -48;
    b.signalPercent = 100;
    b.fromScan = true;
    b.fromMonitor = true;
    b.beaconsSeen = 12;

    ExportContext ctx;
    ctx.backend = "test";
    ctx.interfaceName = "test0";
    ctx.generatedAt = "2026-01-01T00:00:00Z";
    ctx.entries.push_back(b);
    const std::string json = buildJson(ctx);
    CHECK_CONTAINS(json, "\"tool\": \"wifiscope\"");
    CHECK_CONTAINS(json, "\"ssid\": \"LabNet-6E\"");
    CHECK_CONTAINS(json, "\"ssid_hex\": \"4c61624e65742d3645\"");
    CHECK_CONTAINS(json, "\"pmf_required\": true");
    CHECK_CONTAINS(json, "\"wps_rf_bands\": 0,");
    CHECK_CONTAINS(json, "\"wps_device_name\": \"Lab AP\"");
    CHECK_CONTAINS(json, "\"name\": \"Extension: HE Operation\"");
    CHECK_CONTAINS(json, "\"security\": {");
    CHECK(json.find("\"monitor\": null") != std::string::npos);

    const std::string csv = buildCsv(ctx);
    CHECK_CONTAINS(csv, "ssid,bssid,vendor,phy");
    CHECK_CONTAINS(csv, "LabNet-6E,AA:BB:CC:DD:EE:FF");
    CHECK_CONTAINS(csv, ",6135,");

    // Hidden / injected SSID must not leak terminal escape bytes into JSON.
    BssEntry bad;
    bad.ssid = {'B', 'a', 'd', 0x1B, '[', '3', '1', 'm'};
    bad.bssid = Mac{0x02, 0, 0, 0, 0, 1};
    bad.hasBssid = true;
    ExportContext ctx2;
    ctx2.entries.push_back(bad);
    const std::string json2 = buildJson(ctx2);
    CHECK(json2.find('\x1b') == std::string::npos);
    CHECK_CONTAINS(json2, "Bad\\\\x1B[31m");
}

} // namespace

int main() {
    testUtils();
    testSecurityDecode();
    testIeBlob();
    testMalformed();
    testRadiotapParse();
    testMonitorEngine();
    testExport();
    std::cout << (g_failures == 0 ? "ALL TESTS PASSED" : "TESTS FAILED") << " (" << (g_checks - g_failures)
              << "/" << g_checks << " checks)\n";
    return g_failures == 0 ? 0 : 1;
}

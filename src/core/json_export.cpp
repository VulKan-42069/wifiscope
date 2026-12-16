#include "json_export.h"

#include <cmath>
#include <cstdio>
#include <sstream>

#include "ie_parser.h"
#include "oui.h"
#include "util.h"

namespace wifi {
namespace {

std::string jstr(const std::string& s) {
    const std::string clean = sanitizeString(s);
    std::string out;
    out.reserve(clean.size() + 2);
    out.push_back('"');
    for (unsigned char c : clean) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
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

std::string jbool(bool v) { return v ? "true" : "false"; }

std::string jnum(double v) {
    char buf[64];
    if (std::fabs(v - std::llround(v)) < 1e-9) std::snprintf(buf, sizeof(buf), "%.0f", v);
    else std::snprintf(buf, sizeof(buf), "%.3f", v);
    return buf;
}

std::string suitesJson(const std::vector<uint32_t>& suites, bool akm) {
    std::string out = "[";
    for (size_t i = 0; i < suites.size(); ++i) {
        if (i) out += ", ";
        out += "{\"selector\": " + jstr(suiteOuiString(suites[i])) + ", \"name\": " +
               jstr(akm ? akmSuiteName(suites[i]) : cipherSuiteName(suites[i])) + "}";
    }
    out += "]";
    return out;
}

std::string ratesJson(const std::vector<double>& rates) {
    std::string out = "[";
    for (size_t i = 0; i < rates.size(); ++i) {
        if (i) out += ", ";
        out += jnum(rates[i]);
    }
    out += "]";
    return out;
}

std::string entryJson(const BssEntry& b, const std::string& ind) {
    const std::string i2 = ind + "  ";
    const std::string i3 = i2 + "  ";
    std::ostringstream o;
    const SecurityInfo& s = b.dec.sec;
    o << ind << "{\n";
    o << i2 << "\"ssid\": " << jstr(b.displaySsid()) << ",\n";
    o << i2 << "\"ssid_hex\": " << jstr(hexCompact(b.ssid.data(), b.ssid.size())) << ",\n";
    o << i2 << "\"hidden\": " << jbool(b.hiddenSsid) << ",\n";
    o << i2 << "\"ssid_revealed_by_monitor\": " << jbool(b.ssidRevealed) << ",\n";
    o << i2 << "\"bssid\": " << jstr(macToString(b.bssid)) << ",\n";
    o << i2 << "\"vendor\": " << jstr(vendorForMac(b.bssid)) << ",\n";
    o << i2 << "\"phy\": " << jstr(b.phy) << ",\n";
    o << i2 << "\"phy_full\": " << jstr(phyFullLabel(b)) << ",\n";
    o << i2 << "\"phy_from_os\": " << jbool(b.phyFromOs) << ",\n";
    o << i2 << "\"frequency_mhz\": " << b.frequencyMhz << ",\n";
    o << i2 << "\"band_ghz\": " << b.band << ",\n";
    o << i2 << "\"channel\": " << b.channel << ",\n";
    o << i2 << "\"width_mhz\": " << b.widthMhz << ",\n";
    o << i2 << "\"width_80p80\": " << jbool(b.width80p80) << ",\n";
    o << i2 << "\"center_freq_mhz\": " << b.centerFreqMhz << ",\n";
    o << i2 << "\"center_freq_seg1_mhz\": " << b.centerFreqSeg1Mhz << ",\n";
    o << i2 << "\"signal_dbm\": " << (b.hasRssi ? std::to_string(b.rssiDbm) : "null") << ",\n";
    o << i2 << "\"signal_percent\": " << b.signalPercent << ",\n";
    o << i2 << "\"link_quality\": " << b.linkQuality << ",\n";
    o << i2 << "\"beacon_interval_tu\": " << b.beaconInterval << ",\n";
    o << i2 << "\"beacon_interval_ms\": " << jnum(static_cast<double>(b.beaconInterval) * 1.024) << ",\n";
    o << i2 << "\"tsf\": " << b.tsf << ",\n";
    o << i2 << "\"capability\": " << jstr(hexU8(static_cast<uint8_t>(b.capability >> 8)) +
                                          hexU8(static_cast<uint8_t>(b.capability & 0xFF))) << ",\n";
    o << i2 << "\"capability_flags\": " << jstr(capabilityFlags(b.capability)) << ",\n";
    o << i2 << "\"age_ms\": " << (b.hasAge ? std::to_string(b.ageMs) : "null") << ",\n";
    o << i2 << "\"source\": " << jstr(b.fromMonitor && !b.fromScan ? "monitor" : b.fromMonitor ? "scan+monitor" : "scan") << ",\n";

    // security
    o << i2 << "\"security\": {\n";
    o << i3 << "\"class\": " << jstr(securityClass(s, s.privacyBit || (b.capability & 0x10) || b.securityEnabledOs)) << ",\n";
    o << i3 << "\"summary\": " << jstr(securitySummary(s, s.privacyBit || (b.capability & 0x10) || b.securityEnabledOs)) << ",\n";
    o << i3 << "\"label\": " << jstr(entrySecurityLabel(b)) << ",\n";
    o << i3 << "\"privacy_bit\": " << jbool(s.privacyBit) << ",\n";
    o << i3 << "\"rsn_present\": " << jbool(s.rsn) << ",\n";
    o << i3 << "\"wpa_present\": " << jbool(s.wpa) << ",\n";
    o << i3 << "\"wpa_version\": " << s.wpaVersion << ",\n";
    o << i3 << "\"group_cipher\": " << jstr(s.rsn ? cipherSuiteName(s.groupCipher) : s.wpa ? cipherSuiteName(s.wpaGroupCipher) : "") << ",\n";
    o << i3 << "\"pairwise_ciphers\": " << suitesJson(s.rsn ? s.pairwiseCiphers : s.wpaPairwise, false) << ",\n";
    o << i3 << "\"akm_suites\": " << suitesJson(s.rsn ? s.akms : s.wpaAkms, true) << ",\n";
    o << i3 << "\"rsn_capabilities_raw\": " << jstr(hexU8(static_cast<uint8_t>(s.rsnCapabilities >> 8)) +
                                                    hexU8(static_cast<uint8_t>(s.rsnCapabilities & 0xFF))) << ",\n";
    o << i3 << "\"pmf_required\": " << jbool(s.mfpr()) << ",\n";
    o << i3 << "\"pmf_capable\": " << jbool(s.mfpc()) << ",\n";
    o << i3 << "\"mgmt_group_cipher\": " << jstr(s.mgmtGroupCipher ? cipherSuiteName(s.mgmtGroupCipher) : "") << ",\n";
    o << i3 << "\"wps_present\": " << jbool(s.wps) << ",\n";
    o << i3 << "\"wps_summary\": " << jstr(wpsSummary(s)) << ",\n";
    o << i3 << "\"wps_locked\": " << jbool(s.wpsLocked) << ",\n";
    o << i3 << "\"wps_state\": " << jstr(s.wpsState) << ",\n";
    o << i3 << "\"wps_config_methods\": " << jstr(wpsConfigMethodsString(s.wpsConfigMethods)) << ",\n";
    o << i3 << "\"wps_device_name\": " << jstr(s.wpsDeviceName) << ",\n";
    o << i3 << "\"wps_manufacturer\": " << jstr(s.wpsManufacturer) << ",\n";
    o << i3 << "\"wps_model_name\": " << jstr(s.wpsModelName) << ",\n";
    o << i3 << "\"wps_model_number\": " << jstr(s.wpsModelNumber) << ",\n";
    o << i3 << "\"wps_serial\": " << jstr(s.wpsSerialNumber) << ",\n";
    o << i3 << "\"wps_uuid_e\": " << jstr(s.wpsUuidE) << ",\n";
    o << i3 << "\"wps_rf_bands\": " << static_cast<unsigned>(s.wpsRfBands) << ",\n";
    o << i3 << "\"wmm_present\": " << jbool(s.wmm) << "\n";
    o << i2 << "},\n";

    // OS-side
    o << i2 << "\"os\": {\n";
    o << i3 << "\"available_listed\": " << jbool(b.availableListed) << ",\n";
    o << i3 << "\"connected\": " << jbool(b.connected) << ",\n";
    o << i3 << "\"has_profile\": " << jbool(b.hasProfile) << ",\n";
    o << i3 << "\"profile\": " << jstr(b.profileName) << ",\n";
    o << i3 << "\"connectable\": " << jbool(b.connectable) << ",\n";
    o << i3 << "\"security_enabled\": " << jbool(b.securityEnabledOs) << ",\n";
    o << i3 << "\"auth_algorithm\": " << jstr(b.osAuth) << ",\n";
    o << i3 << "\"cipher_algorithm\": " << jstr(b.osCipher) << ",\n";
    o << i3 << "\"flags\": " << b.osFlags << ",\n";
    o << i3 << "\"rate_set_raw\": [";
    for (size_t i = 0; i < b.osRateSet.size(); ++i) {
        if (i) o << ", ";
        o << b.osRateSet[i];
    }
    o << "],\n";
    const OsRateSetView osRates = interpretOsRateSet(b.osRateSet);
    o << i3 << "\"rate_set_mbps\": " << ratesJson(osRates.supported) << ",\n";
    o << i3 << "\"basic_rate_set_mbps\": " << ratesJson(osRates.basic) << ",\n";
    o << i3 << "\"rate_set_alternate_convention\": " << jbool(osRates.alternateConvention) << "\n";
    o << i2 << "},\n";

    o << i2 << "\"rates_mbps\": " << ratesJson(b.dec.rates.supported) << ",\n";
    o << i2 << "\"basic_rates_mbps\": " << ratesJson(b.dec.rates.basic) << ",\n";

    // BSS load
    o << i2 << "\"bss_load\": ";
    if (b.dec.load.present) {
        o << "{\"station_count\": " << b.dec.load.stationCount << ", \"channel_utilization\": "
          << static_cast<unsigned>(b.dec.load.channelUtilization) << ", \"available_capacity\": "
          << b.dec.load.availableCapacity << ", \"has_available_capacity\": "
          << jbool(b.dec.load.hasAvailableCapacity) << "},\n";
    } else {
        o << "null,\n";
    }
    // Country
    o << i2 << "\"country\": ";
    if (b.dec.country.present) {
        o << "{\"code\": " << jstr(b.dec.country.code) << ", \"environment\": "
          << jstr(std::string(1, b.dec.country.environment)) << ", \"channels\": [";
        for (size_t i = 0; i < b.dec.country.channels.size(); ++i) {
            if (i) o << ", ";
            const auto& c = b.dec.country.channels[i];
            o << "{\"first_channel\": " << static_cast<unsigned>(c.firstChannel) << ", \"channel_count\": "
              << static_cast<unsigned>(c.channelCount) << ", \"max_power_dbm\": " << static_cast<unsigned>(c.maxPower) << "}";
        }
        o << "]},\n";
    } else {
        o << "null,\n";
    }
    // HT
    o << i2 << "\"ht\": ";
    if (b.dec.ht.present || b.dec.htOp.present) {
        o << "{\"capabilities_present\": " << jbool(b.dec.ht.present)
          << ", \"capabilities_info\": " << b.dec.ht.info
          << ", \"ampdu_params\": " << static_cast<unsigned>(b.dec.ht.ampdu)
          << ", \"summary\": " << jstr(htCapabilitySummary(b.dec.ht))
          << ", \"operation_present\": " << jbool(b.dec.htOp.present)
          << ", \"primary_channel\": " << static_cast<unsigned>(b.dec.htOp.primaryChannel)
          << ", \"operation_info\": " << b.dec.htOp.info
          << ", \"operation_summary\": " << jstr(htOperationSummary(b.dec.htOp)) << "},\n";
    } else {
        o << "null,\n";
    }
    // VHT
    o << i2 << "\"vht\": ";
    if (b.dec.vht.present || b.dec.vhtOp.present) {
        o << "{\"capabilities_present\": " << jbool(b.dec.vht.present)
          << ", \"capabilities_info\": " << b.dec.vht.info
          << ", \"rx_mcs_map\": " << b.dec.vht.rxMcsMap << ", \"tx_mcs_map\": " << b.dec.vht.txMcsMap
          << ", \"summary\": " << jstr(vhtCapabilitySummary(b.dec.vht))
          << ", \"operation_present\": " << jbool(b.dec.vhtOp.present)
          << ", \"operation_width\": " << static_cast<unsigned>(b.dec.vhtOp.width)
          << ", \"operation_center_seg0\": " << static_cast<unsigned>(b.dec.vhtOp.centerSeg0)
          << ", \"operation_center_seg1\": " << static_cast<unsigned>(b.dec.vhtOp.centerSeg1)
          << ", \"operation_summary\": " << jstr(vhtOperationSummary(b.dec.vhtOp)) << "},\n";
    } else {
        o << "null,\n";
    }
    // HE
    o << i2 << "\"he\": ";
    if (b.dec.he.present || b.dec.heOp.present || b.dec.he6gOp.present) {
        std::string mac, phy, mcs;
        for (uint8_t x : b.dec.he.mac) mac += hexU8(x);
        for (uint8_t x : b.dec.he.phy) phy += hexU8(x);
        mcs = hexCompact(b.dec.he.mcsNss.data(), b.dec.he.mcsNss.size());
        o << "{\"capabilities_present\": " << jbool(b.dec.he.present)
          << ", \"mac_capabilities_hex\": " << jstr(mac)
          << ", \"phy_capabilities_hex\": " << jstr(phy)
          << ", \"mcs_nss_hex\": " << jstr(mcs)
          << ", \"summary\": " << jstr(heCapabilitySummary(b.dec.he))
          << ", \"operation_present\": " << jbool(b.dec.heOp.present)
          << ", \"default_pe_duration\": " << static_cast<unsigned>(b.dec.heOp.defaultPeDuration)
          << ", \"twt_required\": " << jbool(b.dec.heOp.twtRequired)
          << ", \"txop_rts_threshold\": " << b.dec.heOp.txopRtsThreshold
          << ", \"bss_color\": " << static_cast<unsigned>(b.dec.heOp.bssColor)
          << ", \"partial_bss_color\": " << jbool(b.dec.heOp.partialBssColor)
          << ", \"bss_color_disabled\": " << jbool(b.dec.heOp.bssColorDisabled)
          << ", \"basic_mcs_nss\": " << b.dec.heOp.basicMcsNss
          << ", \"operation_summary\": " << jstr(heOperationSummary(b.dec.heOp, b.dec.he6gOp)) << "},\n";
    } else {
        o << "null,\n";
    }
    o << i2 << "\"extended_capabilities_hex\": " << jstr(hexCompact(b.dec.extendedCaps.data(), b.dec.extendedCaps.size())) << ",\n";
    o << i2 << "\"rm_enabled_capabilities_hex\": " << jstr(hexCompact(b.dec.rmEnabledCaps.data(), b.dec.rmEnabledCaps.size())) << ",\n";
    o << i2 << "\"rsnx_hex\": " << jstr(hexCompact(b.dec.rsnx.data(), b.dec.rsnx.size())) << ",\n";

    // Monitor observations
    o << i2 << "\"monitor\": {\n";
    o << i3 << "\"seen\": " << jbool(b.fromMonitor) << ",\n";
    o << i3 << "\"beacons\": " << b.beaconsSeen << ",\n";
    o << i3 << "\"probe_responses\": " << b.probeResponsesSeen << ",\n";
    o << i3 << "\"last_seen_sec\": " << (b.monitorLastSeenSec >= 0 ? jnum(b.monitorLastSeenSec) : "null") << ",\n";
    o << i3 << "\"signal_min\": " << (b.hasMonitorSignal ? std::to_string(b.monitorSignalMin) : "null") << ",\n";
    o << i3 << "\"signal_max\": " << (b.hasMonitorSignal ? std::to_string(b.monitorSignalMax) : "null") << ",\n";
    o << i3 << "\"clients\": [";
    for (size_t i = 0; i < b.clients.size(); ++i) {
        if (i) o << ", ";
        o << "{\"mac\": " << jstr(macToString(b.clients[i].mac)) << ", \"frames\": " << b.clients[i].frames
          << ", \"last_seen_sec\": " << jnum(b.clients[i].lastSeenSec) << "}";
    }
    o << "]\n";
    o << i2 << "},\n";

    // IEs
    o << i2 << "\"information_elements\": [\n";
    for (size_t i = 0; i < b.ies.size(); ++i) {
        const IeElement& el = b.ies[i];
        o << i3 << "{\"id\": " << static_cast<unsigned>(el.id) << ", \"ext\": "
          << (el.hasExt ? std::to_string(el.extId) : "null") << ", \"length\": " << el.body.size()
          << ", \"offset\": " << el.offset << ", \"name\": " << jstr(ieName(el))
          << ", \"hex\": " << jstr(hexCompact(el.body.data(), el.body.size()))
          << ", \"summary\": " << jstr(ieSummary(el)) << "}"
          << (i + 1 < b.ies.size() ? "," : "") << "\n";
    }
    o << i2 << "]\n";
    o << ind << "}";
    return o.str();
}

std::string csvEscape(const std::string& s) {
    bool need = false;
    for (char c : s) {
        if (c == ',' || c == '"' || c == '\n' || c == '\r') {
            need = true;
            break;
        }
    }
    if (!need) return s;
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += "\"\"";
        else out.push_back(c);
    }
    out += "\"";
    return out;
}

} // namespace

std::string buildJson(const ExportContext& ctx) {
    std::ostringstream o;
    o << "{\n";
    o << "  \"tool\": " << jstr(ctx.tool) << ",\n";
    o << "  \"version\": " << jstr(ctx.version) << ",\n";
    o << "  \"generated_at\": " << jstr(ctx.generatedAt) << ",\n";
    o << "  \"backend\": " << jstr(ctx.backend) << ",\n";
    o << "  \"interface\": {\"name\": " << jstr(ctx.interfaceName) << ", \"id\": " << jstr(ctx.interfaceId) << "},\n";
    o << "  \"monitor\": ";
    if (!ctx.hasMonitor) {
        o << "null,\n";
    } else {
        const MonitorSummary& m = ctx.monitor;
        o << "{\n";
        o << "    \"elapsed_sec\": " << jnum(m.elapsedSec) << ",\n";
        o << "    \"total_frames\": " << m.totalFrames << ",\n";
        o << "    \"beacons\": " << m.beacons << ",\n";
        o << "    \"probe_requests\": " << m.probeRequests << ",\n";
        o << "    \"probe_responses\": " << m.probeResponses << ",\n";
        o << "    \"data_frames\": " << m.dataFrames << ",\n";
        o << "    \"control_frames\": " << m.controlFrames << ",\n";
        o << "    \"other_frames\": " << m.otherFrames << ",\n";
        o << "    \"malformed\": " << m.malformed << ",\n";
        o << "    \"bad_fcs\": " << m.badFcs << ",\n";
        o << "    \"frames_per_freq\": [";
        bool first = true;
        for (const auto& kv : m.framesPerFreq) {
            if (!first) o << ", ";
            first = false;
            o << "{\"freq_mhz\": " << kv.first << ", \"frames\": " << kv.second << "}";
        }
        o << "],\n";
        o << "    \"probe_clients\": [";
        for (size_t i = 0; i < m.probers.size(); ++i) {
            if (i) o << ", ";
            o << "{\"mac\": " << jstr(macToString(m.probers[i].mac)) << ", \"ssid\": " << jstr(m.probers[i].ssid)
              << ", \"count\": " << m.probers[i].count << ", \"last_seen_sec\": " << jnum(m.probers[i].lastSeenSec) << "}";
        }
        o << "],\n";
        o << "    \"probed_ssids\": [";
        for (size_t i = 0; i < m.probedSsidCounts.size(); ++i) {
            if (i) o << ", ";
            o << "{\"ssid\": " << jstr(m.probedSsidCounts[i].first) << ", \"count\": " << m.probedSsidCounts[i].second << "}";
        }
        o << "]\n";
        o << "  },\n";
    }
    o << "  \"networks\": [\n";
    for (size_t i = 0; i < ctx.entries.size(); ++i) {
        o << entryJson(ctx.entries[i], "    ");
        if (i + 1 < ctx.entries.size()) o << ",";
        o << "\n";
    }
    o << "  ]\n";
    o << "}\n";
    return o.str();
}

std::string buildCsv(const ExportContext& ctx) {
    std::ostringstream o;
    o << "ssid,bssid,vendor,phy,band_ghz,channel,width_mhz,center_freq_mhz,rssi_dbm,signal_percent,"
         "security_class,security_summary,pmf_required,pmf_capable,wps,connected,has_profile,source,"
         "beacons_seen,probe_responses_seen,clients_seen\r\n";
    for (const BssEntry& b : ctx.entries) {
        const SecurityInfo& s = b.dec.sec;
        const bool privacy = s.privacyBit || (b.capability & 0x10) || b.securityEnabledOs;
        o << csvEscape(b.displaySsid()) << "," << macToString(b.bssid) << "," << csvEscape(vendorForMac(b.bssid)) << ","
          << csvEscape(b.phy) << "," << b.band << "," << b.channel << "," << b.widthMhz << "," << b.centerFreqMhz << ","
          << (b.hasRssi ? std::to_string(b.rssiDbm) : "") << "," << b.signalPercent << ","
          << csvEscape(securityClass(s, privacy)) << "," << csvEscape(securitySummary(s, privacy)) << ","
          << (s.mfpr() ? "true" : "false") << "," << (s.mfpc() ? "true" : "false") << ","
          << (s.wps ? "true" : "false") << "," << (b.connected ? "true" : "false") << ","
          << (b.hasProfile ? "true" : "false") << ","
          << (b.fromMonitor && !b.fromScan ? "monitor" : b.fromMonitor ? "scan+monitor" : "scan") << ","
          << b.beaconsSeen << "," << b.probeResponsesSeen << "," << b.clients.size() << "\r\n";
    }
    return o.str();
}

} // namespace wifi

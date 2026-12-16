#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "model.h"

namespace wifi {

// Parse a raw IE blob (as returned by Windows / Linux / a beacon frame).
// Malformed TLV framing stops parsing and is reported through `error`.
void decodeIeBlob(const std::vector<uint8_t>& blob, DecodedIe& out, std::vector<IeElement>& elements,
                  std::string* error = nullptr);

// Locate the SSID element inside an IE blob (used for probe requests).
bool extractSsidFromIes(const uint8_t* data, size_t len, std::vector<uint8_t>& ssidOut, bool* found = nullptr);

// Fill in SSID, band/channel, channel width, center frequency and PHY from the
// decoded IEs. Does not overwrite an OS-provided PHY name.
void deriveBssFields(BssEntry& bss);

// Human-readable names -------------------------------------------------------
std::string suiteOuiString(uint32_t suite);
std::string cipherSuiteName(uint32_t suite);
std::string akmSuiteName(uint32_t suite);
std::string wpsConfigMethodsString(uint16_t methods);
std::string capabilityFlags(uint16_t capability);

// Security -------------------------------------------------------------------
std::string securityClass(const SecurityInfo& sec, bool privacyBit);
std::string securitySummary(const SecurityInfo& sec, bool privacyBit);
std::string wpsSummary(const SecurityInfo& sec);
std::string entrySecurityLabel(const BssEntry& bss);

// Radio / capacity summaries -------------------------------------------------
std::string phyFullLabel(const BssEntry& bss);
std::string widthLabel(const BssEntry& bss);
std::string htCapabilitySummary(const HtCapabilities& ht);
std::string htOperationSummary(const HtOperationInfo& op);
std::string vhtCapabilitySummary(const VhtCapabilities& vht);
std::string vhtOperationSummary(const VhtOperationInfo& op);
std::string heCapabilitySummary(const HeCapabilities& he);
std::string heOperationSummary(const HeOperationInfo& op, const He6GhzOperationInfo& op6);

// Windows WLAN_RATE_SET entries are USHORTs whose unit/flag convention varies
// between drivers (docs: 0x8000 basic + 0.5 Mbps units). Both conventions are
// recognized and normalized to Mbps.
struct OsRateSetView {
    std::vector<double> supported;
    std::vector<double> basic;
    bool alternateConvention = false;
};
OsRateSetView interpretOsRateSet(const std::vector<uint16_t>& raw);

// "MY, indoor/outdoor · start 36, 8 channels @ 30 dBm"
std::string countrySummary(const CountryInfo& country);

// Information element table --------------------------------------------------
std::string ieName(const IeElement& ie);
std::string ieSummary(const IeElement& ie);

} // namespace wifi

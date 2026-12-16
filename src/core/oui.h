#pragma once

#include <cstdint>
#include <string>

#include "util.h"

namespace wifi {

// Returns the organization for a 24-bit OUI prefix, or nullptr.
const char* lookupOui(uint32_t prefix);

// Human-readable vendor for a MAC address. Handles multicast / locally
// administered addresses and returns an empty string when the OUI is unknown.
std::string vendorForMac(const Mac& mac);

} // namespace wifi

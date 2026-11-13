#pragma once

// Language level: C++11. Pure C++ helpers shared by the Apple backend and its
// offline checks. CoreBluetooth APIs are called only from the ObjC++ source.

#include "platform/BleTypes.h"

#include <cstdint>
#include <string>
#include <vector>

namespace orb { namespace ble { namespace apple_support {

// Normalizes a CBUUID string into the canonical 32-hex form. Accepts 4-hex
// short UUIDs and 32-hex full UUIDs; an invalid input yields an empty string.
std::string NormalizeUuid(const std::string& input);
// Expands a 16-bit UUID to the Bluetooth base UUID.
std::string Uuid16ToString(std::uint16_t value);
// Converts the public DeviceInfo "address" into the opaque Apple identifier
// used by CoreBluetooth. Apple never exposes a MAC address.
std::string OpaqueId(const std::string& input);
// Compares two UUID strings after normalization. True when both are valid and
// identical, or when the textual form only differs by 16-bit shorthand.
bool UuidEquals(const std::string& left, const std::string& right);
// Decodes the CBCharacteristicProperties bitmask into the shared flags.
CharacteristicInfo CharacteristicFromProperties(const CharacteristicId& id, std::uint32_t properties);
// Maps a CBManagerState value (CoreBluetooth enum order) to availability.
bool IsManagerPoweredOn(int state);

} } }  // namespace orb::ble::apple_support
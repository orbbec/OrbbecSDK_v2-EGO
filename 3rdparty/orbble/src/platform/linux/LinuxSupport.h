#pragma once

// Language level: C++11. Portable helpers for the Linux backend. Nothing in
// this header touches D-Bus or the Bluetooth stack, so the same code is used by
// the offline checks and by the production translation units.

#include "platform/BleError.h"
#include "platform/BleTypes.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace orb { namespace ble { namespace linux_support {

// BlueZ prints addresses as AA:BB:CC:DD:EE:FF. Accepts ':' or '-' separators
// and any case; returns an empty string when the input is not exactly six bytes.
std::string NormalizeAddress(const std::string& input);

// Parses a normalized address into the little-endian byte order used by
// sockaddr_l2 and bdaddr_t.
bool AddressToLittleEndian(const std::string& input, std::uint8_t out[6]);

// UUID helpers. Short 16-bit UUIDs are expanded to the Bluetooth base UUID.
std::string NormalizeUuid(const std::string& input);
bool UuidTo16(const std::string& input, std::uint16_t* value);
std::string Uuid16ToString(std::uint16_t value);
// GATT property bits used by IBlePeripheral.
bool HasProperty(std::uint8_t properties, std::uint8_t flag);

// Maps a BlueZ D-Bus error name such as org.bluez.Error.NotConnected.
ErrorCode MapBluezErrorName(const std::string& name);
// Maps an errno value raised while opening or using the ATT L2CAP socket.
ErrorCode MapSocketErrno(int error_number);

// Parses the value of a BlueZ AddressType property.
AddressType ParseBluezAddressType(const std::string& value);

// Reads a 16-bit little-endian field without alignment assumptions.
std::uint16_t ReadLe16(const std::uint8_t* data);

} } }  // namespace orb::ble::linux_support

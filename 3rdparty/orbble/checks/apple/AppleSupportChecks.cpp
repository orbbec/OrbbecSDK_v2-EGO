#include "platform/apple/CoreBluetoothSupport.h"

#include <iostream>
#include <stdexcept>

using namespace orb::ble;
namespace apple_support = orb::ble::apple_support;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

int main() {
    try {
        Require(apple_support::NormalizeUuid("ffe0") == "0000ffe000001000800000805f9b34fb",
                "Short UUID normalization failed.");
        Require(apple_support::NormalizeUuid("0000FFE0-0000-1000-8000-00805F9B34FB") ==
                    "0000ffe000001000800000805f9b34fb",
                "Full UUID normalization failed.");
        Require(apple_support::NormalizeUuid("not-a-uuid").empty(),
                "Invalid UUID was accepted.");
        Require(apple_support::Uuid16ToString(0x180f) == "0000180f-0000-1000-8000-00805f9b34fb",
                "16-bit UUID expansion failed.");
        Require(apple_support::NormalizeUuid(apple_support::Uuid16ToString(0x180f)) ==
                    "0000180f00001000800000805f9b34fb",
                "16-bit expansion and normalization disagree.");

        Require(apple_support::OpaqueId("") == "apple-unknown", "Empty opaque ID was not mapped.");
        Require(apple_support::OpaqueId("E621E1F8-C36C-495A-93FC-0C247A3E6E5F") ==
                    "E621E1F8-C36C-495A-93FC-0C247A3E6E5F",
                "Opaque ID was rewritten.");

        Require(apple_support::UuidEquals("ffe0", "0000ffe0-0000-1000-8000-00805f9b34fb"),
                "Equivalent UUIDs were not equal.");
        Require(!apple_support::UuidEquals("ffe0", "ffe1"), "Different UUIDs compared equal.");
        Require(!apple_support::UuidEquals("", ""), "Empty UUIDs compared equal.");

        CharacteristicId id;
        id.service_uuid = "0000ffe0-0000-1000-8000-00805f9b34fb";
        id.characteristic_uuid = "0000ff03-0000-1000-8000-00805f9b34fb";
        const CharacteristicInfo info = apple_support::CharacteristicFromProperties(id, 0x1Au);
        Require(info.can_read && info.can_write_request && info.can_notify, "Read/write/notify flags were lost.");
        Require(!info.can_write_command && !info.can_indicate, "Unexpected property flags were set.");
        Require(info.id.characteristic_uuid == id.characteristic_uuid, "Characteristic ID was not copied.");

        Require(apple_support::IsManagerPoweredOn(5), "PoweredOn state was not recognized.");
        Require(!apple_support::IsManagerPoweredOn(4), "PoweredOff state was misreported.");

        std::cout << "Apple support checks passed." << std::endl;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Apple support checks failed: " << error.what() << std::endl;
        return 1;
    }
}
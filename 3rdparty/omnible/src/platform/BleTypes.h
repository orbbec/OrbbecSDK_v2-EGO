#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace omnible { namespace ble {

using Bytes = std::vector<std::uint8_t>;
enum class AddressType { Public, Random, Opaque, Unknown };
enum class ScanEvent { Found, Updated };
enum class SubscriptionMode { Notification, Indication };

struct DeviceInfo {
    // Stable backend identifier, not a display name. Apple identifiers stay opaque.
    std::string id;
    std::string name;
    std::string address;
    AddressType address_type = AddressType::Unknown;
    std::int16_t rssi = 0;
    bool connectable = false;
};

struct AdapterInfo {
    std::string id;
    std::string name;
    std::string address;
};

struct CharacteristicId {
    std::string service_uuid;
    std::string characteristic_uuid;
};

struct CharacteristicInfo {
    CharacteristicId id;
    bool can_read = false;
    bool can_write_request = false;
    bool can_write_command = false;
    bool can_notify = false;
    bool can_indicate = false;
};

struct ServiceInfo {
    std::string uuid;
    std::vector<CharacteristicInfo> characteristics;
};

class IBlePeripheral;
using PeripheralPtr = std::shared_ptr<IBlePeripheral>;
// Metadata and payloads are owned values; native platform objects never escape here.
using ScanCallback = std::function<void(DeviceInfo, PeripheralPtr, ScanEvent)>;
using ValueCallback = std::function<void(Bytes)>;

} }  // namespace omnible::ble

#pragma once

// Language level: C++11. Decodes the BlueZ D-Bus payloads used by the backend.
// All functions copy what they need, so no D-Bus object outlives the callback.
//
// Scope: adapter/device discovery and cached properties only. GATT traffic goes
// through the LE ATT socket, never through org.bluez.GattCharacteristic1, so the
// backend has exactly one GATT implementation.

#include "platform/BleTypes.h"

#include <dbus/dbus.h>

#include <cstdint>
#include <string>
#include <vector>

namespace omnible { namespace ble { namespace linux_bluez {

struct BluezDeviceRecord {
    std::string path;
    std::string address;
    std::string name;
    std::string alias;
    AddressType address_type = AddressType::Unknown;
    std::int16_t rssi = 0;
    bool has_rssi = false;
    bool has_connectable = false;
    bool connectable = false;
    std::string adapter_path;
    std::vector<std::string> service_uuids;
};

// One Adapter1 object from GetManagedObjects. Keeping values with the path is
// what makes multi-adapter discovery report each adapter's own power and
// address instead of the last adapter's cached properties.
struct BluezAdapterRecord {
    std::string path;
    bool has_powered = false;
    bool powered = false;
    bool has_discovering = false;
    bool discovering = false;
    bool has_address = false;
    std::string address;
    bool has_alias = false;
    std::string alias;
};

// Only the properties the backend reads are materialised. A missing key is
// "unknown", never "false": the baseline forbids inventing cached state.
struct BluezPropertyMap {
    bool has_address = false;
    std::string address;
    bool has_address_type = false;
    AddressType address_type = AddressType::Unknown;
    bool has_name = false;
    std::string name;
    bool has_alias = false;
    std::string alias;
    bool has_rssi = false;
    std::int16_t rssi = 0;
    bool has_connected = false;
    bool connected = false;
    bool has_powered = false;
    bool powered = false;
    bool has_discovering = false;
    bool discovering = false;
    bool has_connectable = false;
    bool connectable = false;
    bool has_adapter_address = false;
    std::string adapter_address;
    bool has_adapter_alias = false;
    std::string adapter_alias;
};

// Returns the object path carried by an InterfacesAdded signal.
std::string InterfacesAddedPath(DBusMessage* message);
// Returns the object path carried by a PropertiesChanged signal.
std::string SignalObjectPath(DBusMessage* message);
// Decodes InterfacesAdded and returns true when it carries org.bluez.Device1.
bool DecodeInterfacesAdded(DBusMessage* message, BluezDeviceRecord* device);
// Decodes PropertiesChanged for a device or adapter. `interface` receives the
// interface name so callers can reject non-Device1 signals.
bool DecodePropertiesChanged(DBusMessage* message, BluezPropertyMap* properties,
                             std::string* interface = nullptr);
// Decodes ObjectManager.GetManagedObjects. An object is an adapter only when it
// actually exposes org.bluez.Adapter1; BlueZ's root object /org/bluez exposes
// just AgentManager1 / ProfileManager1 and must not be reported as one.
void DecodeManagedObjects(DBusMessage* message, std::vector<BluezDeviceRecord>* devices,
                          std::vector<BluezAdapterRecord>* adapters);
// Decodes a Get(interface, property) reply. The property name is supplied by
// the caller because a D-Bus method return does not repeat it.
bool DecodeVariantProperty(DBusMessage* message, const std::string& property_name,
                           BluezPropertyMap* properties);
bool DecodePropertyDictionary(DBusMessage* message, BluezPropertyMap* properties);
// Decodes the strings in an array reply, used for adapter object paths.
void DecodeStringArray(DBusMessage* message, std::vector<std::string>* values);

} } }  // namespace omnible::ble::linux_bluez

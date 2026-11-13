#include "platform/linux/AttChannel.h"
#include "platform/linux/BluezMessages.h"
#include "platform/linux/LinuxSupport.h"

#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace orb::ble;
namespace support = orb::ble::linux_support;
namespace bluez = orb::ble::linux_bluez;

namespace {

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void CheckAddress() {
    Require(support::NormalizeAddress("AA:bb:01:02:03:04") == "AA:BB:01:02:03:04",
            "Address normalization failed.");
    Require(support::NormalizeAddress("aa-bb-01-02-03-04") == "AA:BB:01:02:03:04",
            "Dash-separated address was rejected.");
    Require(support::NormalizeAddress("AA:BB:01:02:03").empty(), "Short address was accepted.");
    Require(support::NormalizeAddress("AA:BB:01:02:03:04:05").empty(), "Long address was accepted.");
    Require(support::NormalizeAddress("AA:BB:01:02:03:ZZ").empty(), "Non-hex address was accepted.");

    std::uint8_t bytes[6] = {0, 0, 0, 0, 0, 0};
    Require(support::AddressToLittleEndian("AA:BB:CC:DD:EE:FF", bytes), "Address parse failed.");
    const std::uint8_t expected[6] = {0xFF, 0xEE, 0xDD, 0xCC, 0xBB, 0xAA};
    Require(std::memcmp(bytes, expected, sizeof(bytes)) == 0, "Address byte order is wrong.");
}

void CheckUuid() {
    Require(support::NormalizeUuid("0000FFE0-0000-1000-8000-00805F9B34FB") ==
                "0000ffe000001000800000805f9b34fb",
            "UUID normalization failed.");
    std::uint16_t value = 0;
    Require(support::UuidTo16("ffe0", &value) && value == 0xffe0, "Short UUID parse failed.");
    Require(support::UuidTo16("0000ffe0-0000-1000-8000-00805f9b34fb", &value) && value == 0xffe0,
            "Base UUID parse failed.");
    Require(!support::UuidTo16("12345678-0000-1000-8000-00805f9b34fb", &value),
            "Non-base UUID was treated as 16-bit.");
    Require(support::Uuid16ToString(0xffe0) == "0000ffe0-0000-1000-8000-00805f9b34fb",
            "UUID formatting failed.");
}

void CheckAttUuid() {
    const std::uint8_t short_uuid[2] = {0xe0, 0xff};
    Require(AttUuidFromBytes(short_uuid, 2) == "0000ffe0-0000-1000-8000-00805f9b34fb",
            "16-bit ATT UUID was not expanded.");
    Require(AttUuidMatches(short_uuid, 2, "ffe0"), "16-bit ATT UUID did not match.");
    Require(!AttUuidMatches(short_uuid, 2, "fff0"), "A different 16-bit UUID matched.");

    // 128-bit ATT values are little-endian; reverse them into display order.
    std::uint8_t long_uuid[16];
    for (std::size_t index = 0; index < 16; ++index) {
        long_uuid[index] = static_cast<std::uint8_t>(index + 1);
    }
    Require(AttUuidFromBytes(long_uuid, 16) == "100f0e0d-0c0b-0a09-0807-060504030201",
            "128-bit ATT UUID byte order is wrong.");
    Require(!AttUuidMatches(long_uuid, 16, "ffe0"), "128-bit UUID was treated as a short UUID.");
    Require(AttUuidMatches(long_uuid, 16, "100f0e0d-0c0b-0a09-0807-060504030201"),
            "128-bit ATT UUID did not match.");
    Require(!AttUuidMatches(long_uuid, 16, "100f0e0d-0c0b-0a09-0807-060504030202"),
            "A different 128-bit UUID matched.");

    const std::uint8_t invalid[3] = {1, 2, 3};
    Require(!AttUuidMatches(invalid, 3, "ffe0"), "Invalid ATT UUID length matched.");
    Require(AttUuidFromBytes(invalid, 3).empty(), "Invalid ATT UUID length was decoded.");
}

void CheckVariantProperty() {
    DBusMessage* message = dbus_message_new(DBUS_MESSAGE_TYPE_METHOD_RETURN);
    Require(message != nullptr, "Cannot allocate a synthetic Get() reply.");
    DBusMessageIter root;
    DBusMessageIter variant;
    dbus_message_iter_init_append(message, &root);
    dbus_bool_t discovering = TRUE;
    Require(dbus_message_iter_open_container(&root, DBUS_TYPE_VARIANT, "b", &variant),
            "Open Discovering variant failed.");
    Require(dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &discovering),
            "Append Discovering failed.");
    Require(dbus_message_iter_close_container(&root, &variant), "Close Discovering variant failed.");

    bluez::BluezPropertyMap properties;
    Require(bluez::DecodeVariantProperty(message, "Discovering", &properties),
            "Discovering variant was not decoded.");
    Require(properties.has_discovering && properties.discovering,
            "Discovering value was not decoded.");
    dbus_message_unref(message);
}

void CheckErrorMapping() {
    Require(support::MapBluezErrorName("org.bluez.Error.NotReady") == ErrorCode::BluetoothUnavailable,
            "NotReady mapping failed.");
    Require(support::MapBluezErrorName("org.bluez.Error.NotConnected") == ErrorCode::NotConnected,
            "NotConnected mapping failed.");
    Require(support::MapBluezErrorName("org.bluez.Error.DoesNotExist") == ErrorCode::DeviceNotFound,
            "DoesNotExist mapping failed.");
    Require(support::MapBluezErrorName("org.bluez.Error.InProgress") == ErrorCode::Busy,
            "InProgress mapping failed.");
    Require(support::MapBluezErrorName("org.bluez.Error.NotSupported") == ErrorCode::NotSupported,
            "NotSupported mapping failed.");
    Require(support::MapBluezErrorName("org.freedesktop.DBus.Error.TimedOut") == ErrorCode::Timeout,
            "TimedOut mapping failed.");
    Require(support::MapBluezErrorName("org.example.Unknown") == ErrorCode::OperationFailed,
            "Unknown error mapping failed.");
}

void CheckAddressType() {
    Require(support::ParseBluezAddressType("public") == AddressType::Public, "Public parse failed.");
    Require(support::ParseBluezAddressType("RANDOM") == AddressType::Random, "Random parse failed.");
    Require(support::ParseBluezAddressType("") == AddressType::Unknown, "Empty type parse failed.");
    Require(support::ParseBluezAddressType("opaque") == AddressType::Unknown, "Opaque type parse failed.");
}

bool AppendStringEntry(DBusMessageIter* dict, const std::string& key) {
    DBusMessageIter entry;
    DBusMessageIter variant;
    const char* value = "AA:BB:CC:DD:EE:FF";
    const char* key_text = key.c_str();
    if (!dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry)) return false;
    if (!dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key_text)) return false;
    if (!dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &variant)) return false;
    if (!dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &value)) return false;
    return dbus_message_iter_close_container(&entry, &variant) &&
           dbus_message_iter_close_container(dict, &entry);
}

bool AppendBoolEntry(DBusMessageIter* dict, const std::string& key, bool value) {
    DBusMessageIter entry;
    DBusMessageIter variant;
    const char* key_text = key.c_str();
    dbus_bool_t raw = value ? TRUE : FALSE;
    if (!dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry)) return false;
    if (!dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key_text)) return false;
    if (!dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "b", &variant)) return false;
    if (!dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &raw)) return false;
    return dbus_message_iter_close_container(&entry, &variant) &&
           dbus_message_iter_close_container(dict, &entry);
}

void CheckInterfacesAdded() {
    DBusMessage* message = dbus_message_new_signal("/org/bluez/hci0",
                                                   "org.freedesktop.DBus.ObjectManager",
                                                   "InterfacesAdded");
    Require(message != nullptr, "Cannot allocate a synthetic InterfacesAdded.");
    DBusMessageIter root;
    DBusMessageIter interfaces;
    DBusMessageIter interface_entry;
    DBusMessageIter properties;
    dbus_message_iter_init_append(message, &root);
    const char* path = "/org/bluez/hci0/dev_AA_BB_CC_DD_EE_FF";
    Require(dbus_message_iter_append_basic(&root, DBUS_TYPE_OBJECT_PATH, &path), "Append path failed.");
    Require(dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "{sa{sv}}", &interfaces),
            "Open interface map failed.");
    Require(dbus_message_iter_open_container(&interfaces, DBUS_TYPE_DICT_ENTRY, nullptr, &interface_entry),
            "Open interface entry failed.");
    const char* device_interface = "org.bluez.Device1";
    Require(dbus_message_iter_append_basic(&interface_entry, DBUS_TYPE_STRING, &device_interface),
            "Append device interface failed.");
    Require(dbus_message_iter_open_container(&interface_entry, DBUS_TYPE_ARRAY, "{sv}", &properties),
            "Open device properties failed.");
    Require(AppendBoolEntry(&properties, "Connectable", true), "Append Connectable failed.");
    Require(AppendStringEntry(&properties, "Address"), "Append Address failed.");
    const char* device_adapter = "/org/bluez/hci0";
    {
        DBusMessageIter entry;
        DBusMessageIter variant;
        const char* key = "Adapter";
        Require(dbus_message_iter_open_container(&properties, DBUS_TYPE_DICT_ENTRY, nullptr, &entry),
                "Open Adapter entry failed.");
        Require(dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key), "Append Adapter key failed.");
        Require(dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "o", &variant),
                "Open Adapter variant failed.");
        Require(dbus_message_iter_append_basic(&variant, DBUS_TYPE_OBJECT_PATH, &device_adapter),
                "Append Adapter value failed.");
        Require(dbus_message_iter_close_container(&entry, &variant), "Close Adapter variant failed.");
        Require(dbus_message_iter_close_container(&properties, &entry), "Close Adapter entry failed.");
    }
    {
        DBusMessageIter entry;
        DBusMessageIter variant;
        DBusMessageIter uuids;
        const char* key = "ServiceUUIDs";
        const char* uuid = "180d";
        Require(dbus_message_iter_open_container(&properties, DBUS_TYPE_DICT_ENTRY, nullptr, &entry),
                "Open ServiceUUIDs entry failed.");
        Require(dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key), "Append ServiceUUIDs key failed.");
        Require(dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "as", &variant),
                "Open ServiceUUIDs variant failed.");
        Require(dbus_message_iter_open_container(&variant, DBUS_TYPE_ARRAY, "s", &uuids),
                "Open ServiceUUIDs array failed.");
        Require(dbus_message_iter_append_basic(&uuids, DBUS_TYPE_STRING, &uuid), "Append ServiceUUIDs value failed.");
        Require(dbus_message_iter_close_container(&variant, &uuids), "Close ServiceUUIDs array failed.");
        Require(dbus_message_iter_close_container(&entry, &variant), "Close ServiceUUIDs variant failed.");
        Require(dbus_message_iter_close_container(&properties, &entry), "Close ServiceUUIDs entry failed.");
    }
    Require(dbus_message_iter_close_container(&interface_entry, &properties), "Close properties failed.");
    Require(dbus_message_iter_close_container(&interfaces, &interface_entry), "Close interface failed.");
    Require(dbus_message_iter_close_container(&root, &interfaces), "Close interface map failed.");

    bluez::BluezDeviceRecord device;
    Require(bluez::DecodeInterfacesAdded(message, &device), "InterfacesAdded was not decoded.");
    Require(device.address == "AA:BB:CC:DD:EE:FF", "InterfacesAdded address was not decoded.");
    Require(device.has_connectable && device.connectable, "InterfacesAdded Connectable was not decoded.");
    Require(device.adapter_path == device_adapter, "InterfacesAdded Adapter was not decoded.");
    Require(device.service_uuids.size() == 1 && device.service_uuids[0] == "180d",
            "InterfacesAdded ServiceUUIDs were not decoded.");
    Require(bluez::InterfacesAddedPath(message) == path, "InterfacesAdded path was not decoded.");
    dbus_message_unref(message);
}

void CheckManagedObjects() {
    DBusMessage* message = dbus_message_new_signal("/", "org.freedesktop.DBus.ObjectManager",
                                                   "GetManagedObjects");
    Require(message != nullptr, "Cannot allocate a synthetic GetManagedObjects.");
    DBusMessageIter root;
    DBusMessageIter objects;
    DBusMessageIter object_entry;
    DBusMessageIter interfaces;
    DBusMessageIter interface_entry;
    DBusMessageIter properties;
    dbus_message_iter_init_append(message, &root);
    Require(dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "{oa{sa{sv}}}", &objects),
            "Open object map failed.");

    // Real BlueZ publishes /org/bluez alongside /org/bluez/hci0. That root only
    // owns AgentManager1 / ProfileManager1, so it must never be reported as an
    // adapter; doing so sends Adapter1.Powered to an object without Adapter1.
    {
        const char* root_path = "/org/bluez";
        DBusMessageIter root_object;
        DBusMessageIter root_interfaces;
        DBusMessageIter root_interface;
        DBusMessageIter root_properties;
        Require(dbus_message_iter_open_container(&objects, DBUS_TYPE_DICT_ENTRY, nullptr, &root_object),
                "Open BlueZ root object failed.");
        Require(dbus_message_iter_append_basic(&root_object, DBUS_TYPE_OBJECT_PATH, &root_path),
                "Append BlueZ root path failed.");
        Require(dbus_message_iter_open_container(&root_object, DBUS_TYPE_ARRAY, "{sa{sv}}", &root_interfaces),
                "Open BlueZ root interfaces failed.");
        Require(dbus_message_iter_open_container(&root_interfaces, DBUS_TYPE_DICT_ENTRY, nullptr,
                                                 &root_interface),
                "Open BlueZ root interface failed.");
        const char* manager_interface = "org.bluez.AgentManager1";
        Require(dbus_message_iter_append_basic(&root_interface, DBUS_TYPE_STRING, &manager_interface),
                "Append AgentManager1 interface failed.");
        Require(dbus_message_iter_open_container(&root_interface, DBUS_TYPE_ARRAY, "{sv}", &root_properties),
                "Open AgentManager1 properties failed.");
        Require(dbus_message_iter_close_container(&root_interface, &root_properties),
                "Close AgentManager1 properties failed.");
        Require(dbus_message_iter_close_container(&root_interfaces, &root_interface),
                "Close BlueZ root interface failed.");
        Require(dbus_message_iter_close_container(&root_object, &root_interfaces),
                "Close BlueZ root interfaces failed.");
        Require(dbus_message_iter_close_container(&objects, &root_object),
                "Close BlueZ root object failed.");
    }

    const char* adapter_path = "/org/bluez/hci0";
    dbus_bool_t adapter_powered = TRUE;
    Require(dbus_message_iter_open_container(&objects, DBUS_TYPE_DICT_ENTRY, nullptr, &object_entry),
            "Open adapter object failed.");
    Require(dbus_message_iter_append_basic(&object_entry, DBUS_TYPE_OBJECT_PATH, &adapter_path),
            "Append adapter path failed.");
    Require(dbus_message_iter_open_container(&object_entry, DBUS_TYPE_ARRAY, "{sa{sv}}", &interfaces),
            "Open adapter interfaces failed.");
    Require(dbus_message_iter_open_container(&interfaces, DBUS_TYPE_DICT_ENTRY, nullptr, &interface_entry),
            "Open adapter interface failed.");
    const char* adapter_interface = "org.bluez.Adapter1";
    Require(dbus_message_iter_append_basic(&interface_entry, DBUS_TYPE_STRING, &adapter_interface),
            "Append adapter interface failed.");
    Require(dbus_message_iter_open_container(&interface_entry, DBUS_TYPE_ARRAY, "{sv}", &properties),
            "Open adapter properties failed.");
    const char* powered_key = "Powered";
    DBusMessageIter powered_variant;
    DBusMessageIter property_entry;
    Require(dbus_message_iter_open_container(&properties, DBUS_TYPE_DICT_ENTRY, nullptr, &property_entry),
            "Open Powered entry failed.");
    Require(dbus_message_iter_append_basic(&property_entry, DBUS_TYPE_STRING, &powered_key),
            "Append Powered key failed.");
    Require(dbus_message_iter_open_container(&property_entry, DBUS_TYPE_VARIANT, "b", &powered_variant),
            "Open Powered variant failed.");
    Require(dbus_message_iter_append_basic(&powered_variant, DBUS_TYPE_BOOLEAN, &adapter_powered),
            "Append Powered value failed.");
    Require(dbus_message_iter_close_container(&property_entry, &powered_variant),
            "Close Powered variant failed.");
    Require(dbus_message_iter_close_container(&properties, &property_entry), "Close Powered entry failed.");
    Require(dbus_message_iter_close_container(&interface_entry, &properties), "Close adapter properties failed.");
    Require(dbus_message_iter_close_container(&interfaces, &interface_entry), "Close adapter interface failed.");
    Require(dbus_message_iter_close_container(&object_entry, &interfaces), "Close adapter interfaces failed.");
    Require(dbus_message_iter_close_container(&objects, &object_entry), "Close adapter object failed.");

    Require(dbus_message_iter_close_container(&root, &objects), "Close object map failed.");
    std::vector<bluez::BluezDeviceRecord> devices;
    std::vector<bluez::BluezAdapterRecord> adapters;
    bluez::DecodeManagedObjects(message, &devices, &adapters);
    Require(adapters.size() == 1 && adapters[0].path == adapter_path, "Managed adapter path was lost.");
    Require(adapters[0].has_powered && adapters[0].powered, "Managed adapter Powered was lost.");
    Require(devices.empty(), "Adapter object was misreported as a device.");
    Require(adapters.size() == 1, "The /org/bluez root object was misreported as an adapter.");
    dbus_message_unref(message);
}

void CheckPropertiesChanged() {
    DBusMessage* message = dbus_message_new_signal("/org/bluez/hci0",
                                                   "org.freedesktop.DBus.Properties",
                                                   "PropertiesChanged");
    Require(message != nullptr, "Cannot allocate a synthetic D-Bus signal.");
    DBusMessageIter root;
    DBusMessageIter dict;
    DBusMessageIter entry;
    DBusMessageIter variant;
    DBusMessageIter array;
    dbus_message_iter_init_append(message, &root);
    const char* interface = "org.bluez.Device1";
    Require(dbus_message_iter_append_basic(&root, DBUS_TYPE_STRING, &interface), "Append interface failed.");
    Require(dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "{sv}", &dict),
            "Open property dictionary failed.");

    const char* address_key = "Address";
    const char* address_value = "AA:BB:CC:DD:EE:FF";
    Require(dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry),
            "Open address entry failed.");
    Require(dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &address_key), "Append address key failed.");
    Require(dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &variant), "Open address variant failed.");
    Require(dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &address_value), "Append address failed.");
    Require(dbus_message_iter_close_container(&entry, &variant), "Close address variant failed.");
    Require(dbus_message_iter_close_container(&dict, &entry), "Close address entry failed.");

    const char* typed_key = "AddressType";
    const char* typed_value = "random";
    Require(dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry),
            "Open type entry failed.");
    Require(dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &typed_key), "Append type key failed.");
    Require(dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &variant), "Open type variant failed.");
    Require(dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &typed_value), "Append type failed.");
    Require(dbus_message_iter_close_container(&entry, &variant), "Close type variant failed.");
    Require(dbus_message_iter_close_container(&dict, &entry), "Close type entry failed.");
    Require(dbus_message_iter_close_container(&root, &dict), "Close property dictionary failed.");
    Require(dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "s", &array), "Open invalidated array failed.");
    Require(dbus_message_iter_close_container(&root, &array), "Close invalidated array failed.");

    bluez::BluezPropertyMap properties;
    std::string changed_interface;
    Require(bluez::DecodePropertiesChanged(message, &properties, &changed_interface),
            "PropertiesChanged was not decoded.");
    Require(changed_interface == "org.bluez.Device1", "PropertiesChanged interface was lost.");
    Require(properties.has_address && properties.address == "AA:BB:CC:DD:EE:FF",
            "Address property was not decoded.");
    Require(properties.has_address_type && properties.address_type == AddressType::Random,
            "AddressType property was not decoded.");
    dbus_message_unref(message);
}

}  // namespace

int main() {
    try {
        CheckAddress();
        CheckUuid();
        CheckAttUuid();
        CheckErrorMapping();
        CheckAddressType();
        CheckVariantProperty();
        CheckInterfacesAdded();
        CheckManagedObjects();
        CheckPropertiesChanged();
        std::cout << "Linux support checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Linux support checks failed: " << error.what() << '\n';
        return 1;
    }
}

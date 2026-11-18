#include "platform/linux/BluezMessages.h"

#include "platform/linux/LinuxSupport.h"

#include <cstring>

namespace omnible { namespace ble { namespace linux_bluez {
namespace {

const char kDeviceInterface[] = "org.bluez.Device1";
const char kAdapterInterface[] = "org.bluez.Adapter1";

std::string StringFromIter(DBusMessageIter* iter) {
    if (dbus_message_iter_get_arg_type(iter) != DBUS_TYPE_STRING &&
        dbus_message_iter_get_arg_type(iter) != DBUS_TYPE_OBJECT_PATH) {
        return std::string();
    }
    const char* value = nullptr;
    dbus_message_iter_get_basic(iter, &value);
    return value != nullptr ? std::string(value) : std::string();
}

bool BoolFromIter(DBusMessageIter* iter) {
    if (dbus_message_iter_get_arg_type(iter) != DBUS_TYPE_BOOLEAN) return false;
    dbus_bool_t value = FALSE;
    dbus_message_iter_get_basic(iter, &value);
    return value != FALSE;
}

bool Int16FromIter(DBusMessageIter* iter, std::int16_t* value) {
    if (value == nullptr || dbus_message_iter_get_arg_type(iter) != DBUS_TYPE_INT16) return false;
    dbus_int16_t raw = 0;
    dbus_message_iter_get_basic(iter, &raw);
    *value = static_cast<std::int16_t>(raw);
    return true;
}

// Applies one property value. Unknown keys are ignored so a newer BlueZ that
// adds properties stays compatible.
void ApplyProperty(const std::string& key, DBusMessageIter* variant, BluezPropertyMap* map,
                   BluezDeviceRecord* device) {
    DBusMessageIter value;
    if (dbus_message_iter_get_arg_type(variant) != DBUS_TYPE_VARIANT) return;
    dbus_message_iter_recurse(variant, &value);
    const int type = dbus_message_iter_get_arg_type(&value);

    if (key == "Address" && type == DBUS_TYPE_STRING) {
        map->has_address = true;
        map->address = StringFromIter(&value);
        if (device != nullptr) device->address = map->address;
    } else if (key == "AddressType" && type == DBUS_TYPE_STRING) {
        map->has_address_type = true;
        map->address_type = linux_support::ParseBluezAddressType(StringFromIter(&value));
        if (device != nullptr) device->address_type = map->address_type;
    } else if (key == "Name" && type == DBUS_TYPE_STRING) {
        map->has_name = true;
        map->name = StringFromIter(&value);
        if (device != nullptr) device->name = map->name;
    } else if (key == "Alias" && type == DBUS_TYPE_STRING) {
        map->has_alias = true;
        map->alias = StringFromIter(&value);
        if (device != nullptr) device->alias = map->alias;
    } else if (key == "RSSI" && type == DBUS_TYPE_INT16) {
        std::int16_t rssi = 0;
        if (Int16FromIter(&value, &rssi)) {
            map->has_rssi = true;
            map->rssi = rssi;
            if (device != nullptr) {
                device->has_rssi = true;
                device->rssi = rssi;
            }
        }
    } else if (key == "Connectable" && type == DBUS_TYPE_BOOLEAN) {
        map->has_connectable = true;
        map->connectable = BoolFromIter(&value);
        if (device != nullptr) {
            device->has_connectable = true;
            device->connectable = map->connectable;
        }
    } else if (key == "Connected" && type == DBUS_TYPE_BOOLEAN) {
        map->has_connected = true;
        map->connected = BoolFromIter(&value);
    } else if (key == "Powered" && type == DBUS_TYPE_BOOLEAN) {
        map->has_powered = true;
        map->powered = BoolFromIter(&value);
    } else if (key == "Discovering" && type == DBUS_TYPE_BOOLEAN) {
        map->has_discovering = true;
        map->discovering = BoolFromIter(&value);
    } else if (key == "Adapter" && type == DBUS_TYPE_OBJECT_PATH && device != nullptr) {
        device->adapter_path = StringFromIter(&value);
    } else if (key == "ServiceUUIDs" && type == DBUS_TYPE_ARRAY && device != nullptr) {
        device->service_uuids.clear();
        DBusMessageIter item;
        dbus_message_iter_recurse(&value, &item);
        while (dbus_message_iter_get_arg_type(&item) == DBUS_TYPE_STRING) {
            const std::string uuid = StringFromIter(&item);
            if (!uuid.empty()) device->service_uuids.push_back(uuid);
            dbus_message_iter_next(&item);
        }
    }
}

// Parses an a{sv} block. `device` is optional.
void DecodePropertyDict(DBusMessageIter* dict, BluezPropertyMap* map, BluezDeviceRecord* device) {
    if (map == nullptr) return;
    DBusMessageIter entry;
    dbus_message_iter_recurse(dict, &entry);
    while (dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter fields;
        dbus_message_iter_recurse(&entry, &fields);
        const std::string key = StringFromIter(&fields);
        if (!dbus_message_iter_next(&fields)) break;
        ApplyProperty(key, &fields, map, device);
        dbus_message_iter_next(&entry);
    }
}

// Decodes a{sa{sv}} and picks org.bluez.Device1 / org.bluez.Adapter1.
// is_adapter reports whether the object really owns org.bluez.Adapter1.
// BlueZ also publishes unrelated objects such as /org/bluez, which only owns
// AgentManager1 / ProfileManager1; path shapes alone must not classify those as
// adapters, or Powered writes go to an object without the Adapter1 interface.
bool DecodeInterfaceMap(DBusMessageIter* dict, BluezDeviceRecord* device, BluezPropertyMap* map,
                        bool* is_adapter) {
    bool found = false;
    if (is_adapter != nullptr) *is_adapter = false;
    DBusMessageIter entry;
    dbus_message_iter_recurse(dict, &entry);
    while (dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter fields;
        dbus_message_iter_recurse(&entry, &fields);
        const std::string interface = StringFromIter(&fields);
        if (dbus_message_iter_next(&fields) && dbus_message_iter_get_arg_type(&fields) == DBUS_TYPE_ARRAY) {
            if (interface == kDeviceInterface && device != nullptr && map != nullptr) {
                DecodePropertyDict(&fields, map, device);
                found = true;
            } else if (interface == kAdapterInterface) {
                if (is_adapter != nullptr) *is_adapter = true;
                if (map == nullptr) {
                    dbus_message_iter_next(&entry);
                    continue;
                }
                DBusMessageIter adapter_entry;
                dbus_message_iter_recurse(&fields, &adapter_entry);
                while (dbus_message_iter_get_arg_type(&adapter_entry) == DBUS_TYPE_DICT_ENTRY) {
                    DBusMessageIter adapter_fields;
                    dbus_message_iter_recurse(&adapter_entry, &adapter_fields);
                    const std::string key = StringFromIter(&adapter_fields);
                    if (dbus_message_iter_next(&adapter_fields) &&
                        dbus_message_iter_get_arg_type(&adapter_fields) == DBUS_TYPE_VARIANT) {
                        DBusMessageIter variant;
                        dbus_message_iter_recurse(&adapter_fields, &variant);
                        if (key == "Address") {
                            map->has_adapter_address = true;
                            map->adapter_address = StringFromIter(&variant);
                        } else if (key == "Alias") {
                            map->has_adapter_alias = true;
                            map->adapter_alias = StringFromIter(&variant);
                        } else if (key == "Powered") {
                            map->has_powered = true;
                            map->powered = BoolFromIter(&variant);
                        } else if (key == "Discovering") {
                            map->has_discovering = true;
                            map->discovering = BoolFromIter(&variant);
                        }
                    }
                    dbus_message_iter_next(&adapter_entry);
                }
            }
        }
        dbus_message_iter_next(&entry);
    }
    return found;
}

}  // namespace

std::string InterfacesAddedPath(DBusMessage* message) {
    if (message == nullptr) return std::string();
    DBusMessageIter iter;
    if (!dbus_message_iter_init(message, &iter)) return std::string();
    return StringFromIter(&iter);
}

std::string SignalObjectPath(DBusMessage* message) {
    if (message == nullptr) return std::string();
    const char* path = dbus_message_get_path(message);
    return path != nullptr ? std::string(path) : std::string();
}

bool DecodeInterfacesAdded(DBusMessage* message, BluezDeviceRecord* device) {
    if (message == nullptr || device == nullptr) return false;
    DBusMessageIter iter;
    if (!dbus_message_iter_init(message, &iter)) return false;
    if (!dbus_message_iter_next(&iter)) return false;
    if (dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_ARRAY) return false;
    BluezPropertyMap map;
    BluezDeviceRecord record;
    if (!DecodeInterfaceMap(&iter, &record, &map, nullptr)) return false;
    *device = record;
    return true;
}

bool DecodePropertiesChanged(DBusMessage* message, BluezPropertyMap* properties,
                             std::string* interface) {
    if (message == nullptr || properties == nullptr) return false;
    DBusMessageIter iter;
    if (!dbus_message_iter_init(message, &iter)) return false;
    const std::string changed_interface = StringFromIter(&iter);
    if (changed_interface.empty() || !dbus_message_iter_next(&iter)) return false;
    if (interface != nullptr) *interface = changed_interface;
    if (dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_ARRAY) return false;
    DecodePropertyDict(&iter, properties, nullptr);
    return true;
}

void DecodeManagedObjects(DBusMessage* message, std::vector<BluezDeviceRecord>* devices,
                          std::vector<BluezAdapterRecord>* adapters) {
    if (message == nullptr || devices == nullptr) return;
    DBusMessageIter iter;
    if (!dbus_message_iter_init(message, &iter)) return;
    if (dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_ARRAY) return;
    DBusMessageIter entry;
    dbus_message_iter_recurse(&iter, &entry);
    while (dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter fields;
        dbus_message_iter_recurse(&entry, &fields);
        const std::string path = StringFromIter(&fields);
        if (!dbus_message_iter_next(&fields) || dbus_message_iter_get_arg_type(&fields) != DBUS_TYPE_ARRAY) {
            dbus_message_iter_next(&entry);
            continue;
        }
        BluezDeviceRecord record;
        record.path = path;
        BluezPropertyMap map;
        bool is_adapter = false;
        const bool is_device = DecodeInterfaceMap(&fields, &record, &map, &is_adapter);
        if (is_device) {
            devices->push_back(record);
        } else if (adapters != nullptr && is_adapter) {
            // Properties are kept per object path. Multi-adapter machines must
            // not inherit the last adapter's address or powered flag.
            BluezAdapterRecord adapter;
            adapter.path = path;
            adapter.has_powered = map.has_powered;
            adapter.powered = map.powered;
            adapter.has_discovering = map.has_discovering;
            adapter.discovering = map.discovering;
            adapter.has_address = map.has_adapter_address;
            adapter.address = map.adapter_address;
            adapter.has_alias = map.has_adapter_alias;
            adapter.alias = map.adapter_alias;
            adapters->push_back(adapter);
        }
        dbus_message_iter_next(&entry);
    }
}

bool DecodeVariantProperty(DBusMessage* message, const std::string& property_name,
                           BluezPropertyMap* properties) {
    if (message == nullptr || properties == nullptr) return false;
    DBusMessageIter iter;
    if (!dbus_message_iter_init(message, &iter)) return false;
    // A Get() reply contains the property value directly in a variant.
    if (dbus_message_iter_get_arg_type(&iter) == DBUS_TYPE_VARIANT) {
        ApplyProperty(property_name, &iter, properties, nullptr);
    }
    return true;
}

bool DecodePropertyDictionary(DBusMessage* message, BluezPropertyMap* properties) {
    if (message == nullptr || properties == nullptr) return false;
    DBusMessageIter iter;
    if (!dbus_message_iter_init(message, &iter)) return false;
    if (dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_ARRAY) return false;
    DecodePropertyDict(&iter, properties, nullptr);
    return true;
}

void DecodeStringArray(DBusMessage* message, std::vector<std::string>* values) {
    if (message == nullptr || values == nullptr) return;
    DBusMessageIter iter;
    if (!dbus_message_iter_init(message, &iter)) return;
    if (dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_ARRAY) return;
    DBusMessageIter entry;
    dbus_message_iter_recurse(&iter, &entry);
    while (dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_STRING ||
           dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_OBJECT_PATH) {
        values->push_back(StringFromIter(&entry));
        dbus_message_iter_next(&entry);
    }
}

} } }  // namespace omnible::ble::linux_bluez

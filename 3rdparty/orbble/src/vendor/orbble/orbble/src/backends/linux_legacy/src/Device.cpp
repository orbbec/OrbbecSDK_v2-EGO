#include <orbbluez_legacy/Device.h>
#include <orbbluez_legacy/Exceptions.h>
#include <orbbluez_legacy/Service.h>

#include <orbdbus_legacy/base/Path.h>
#include <orbdbus_legacy/interfaces/ObjectManager.h>

#include <sstream>

using namespace OrbBluezLegacy;

Device::Device(std::shared_ptr<OrbDBusLegacy::Connection> conn, const std::string& bus_name, const std::string& path)
    : Proxy(conn, bus_name, path) {}

Device::~Device() {}

std::shared_ptr<OrbDBusLegacy::Proxy> Device::path_create(const std::string& path) {
    const std::string next_child = OrbDBusLegacy::Path::next_child_strip(_path, path);

    if (next_child.find("service") == 0) {
        auto child = std::make_shared<Service>(_conn, _bus_name, path);
        return std::static_pointer_cast<OrbDBusLegacy::Proxy>(child);
    } else {
        return std::make_shared<Proxy>(_conn, _bus_name, path);
    }
}

std::shared_ptr<Device1> Device::device1() {
    return std::dynamic_pointer_cast<Device1>(interface_get("org.bluez.Device1"));
}

std::shared_ptr<Battery1> Device::battery1() {
    return std::dynamic_pointer_cast<Battery1>(interface_get("org.bluez.Battery1"));
}

void Device::refresh_gatt_tree() {
    auto object_manager = std::make_shared<OrbDBusLegacy::ObjectManager>(_conn, _bus_name, "/");
    auto managed_objects = object_manager->GetManagedObjects();

    for (const auto& [path, managed_interfaces] : managed_objects.get_dict_object_path()) {
        if (path == _path) continue;
        if (!OrbDBusLegacy::Path::is_descendant(_path, path)) continue;

        path_add(path, managed_interfaces);
    }
}

std::vector<std::shared_ptr<Service>> Device::services() {
    auto result = children_casted_with_prefix<Service>("service");
    if (!result.empty()) {
        return result;
    }

    if (!connected() || !services_resolved()) {
        return result;
    }

    refresh_gatt_tree();
    return children_casted_with_prefix<Service>("service");
}

std::string Device::gatt_tree_debug() {
    try {
        auto object_manager = std::make_shared<OrbDBusLegacy::ObjectManager>(_conn, _bus_name, "/");
        const auto managed_objects = object_manager->GetManagedObjects().get_dict_object_path();

        std::vector<std::string> sample_paths;
        size_t descendant_count = 0;
        for (const auto& [path, _] : managed_objects) {
            if (!OrbDBusLegacy::Path::is_descendant(_path, path)) {
                continue;
            }

            ++descendant_count;
            if (sample_paths.size() < 8) {
                sample_paths.push_back(path);
            }
        }

        const std::string introspection = introspect();
        const bool introspect_has_service = introspection.find("service") != std::string::npos;

        std::ostringstream stream;
        stream << "managed_descendants=" << descendant_count << ", sample_paths=";
        if (sample_paths.empty()) {
            stream << "<none>";
        } else {
            for (size_t index = 0; index < sample_paths.size(); ++index) {
                if (index != 0) {
                    stream << ", ";
                }
                stream << sample_paths[index];
            }
        }
        stream << ", introspect_has_service=" << (introspect_has_service ? 1 : 0);
        return stream.str();
    } catch (const std::exception& ex) {
        return std::string("debug-error=") + ex.what();
    }
}

std::shared_ptr<Service> Device::get_service(const std::string& uuid) {
    auto services_all = services();

    for (auto& service : services_all) {
        if (service->uuid() == uuid) {
            return service;
        }
    }

    throw Exception::ServiceNotFoundException(uuid);
}

std::shared_ptr<Characteristic> Device::get_characteristic(const std::string& service_uuid,
                                                           const std::string& characteristic_uuid) {
    auto service = get_service(service_uuid);
    return service->get_characteristic(characteristic_uuid);
}

void Device::pair() { device1()->Pair(); }

void Device::cancel_pairing() { device1()->CancelPairing(); }

void Device::connect() { device1()->Connect(); }

bool Device::prefer_low_energy_bearer() noexcept {
    try {
        device1()->PreferredBearer("le");
        return true;
    } catch (...) {
        return false;
    }
}

void Device::disconnect() { device1()->Disconnect(); }

std::string Device::address() { return device1()->Address(); }

std::string Device::address_type() { return device1()->AddressType(); }

std::string Device::name() { return device1()->Name(); }

std::string Device::alias() { return device1()->Alias(); }

int16_t Device::rssi() { return device1()->RSSI(); }

int16_t Device::tx_power() { return device1()->TxPower(); }

std::vector<std::string> Device::uuids() { return device1()->UUIDs(); }

std::map<uint16_t, ByteArray> Device::manufacturer_data() { return device1()->ManufacturerData(); }

std::map<std::string, ByteArray> Device::service_data() { return device1()->ServiceData(); }

bool Device::paired() { return device1()->Paired(); }

bool Device::connected() { return device1()->Connected(); }

bool Device::services_resolved() { return device1()->ServicesResolved(); }

void Device::set_on_disconnected(std::function<void()> callback) { device1()->OnDisconnected.load(callback); }

void Device::clear_on_disconnected() { device1()->OnDisconnected.unload(); }

void Device::set_on_services_resolved(std::function<void()> callback) { device1()->OnServicesResolved.load(callback); }

void Device::clear_on_services_resolved() { device1()->OnServicesResolved.unload(); }

bool Device::has_battery_interface() { return interface_exists("org.bluez.Battery1"); }

uint8_t Device::battery_percentage() { return battery1()->Percentage(); }

void Device::set_on_battery_percentage_changed(std::function<void(uint8_t new_value)> callback) {
    battery1()->OnPercentageChanged.load([this, callback]() { callback(battery1()->Percentage()); });
    // As the `property_changed` callback only occurs when the property is changed, we need to manually
    // call the callback once to make sure the callback is called with the current value.
    battery1()->OnPercentageChanged();
}

void Device::clear_on_battery_percentage_changed() { battery1()->OnPercentageChanged.unload(); }

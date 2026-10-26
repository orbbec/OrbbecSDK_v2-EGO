#ifndef ORBBLE_LINUX_BLUEZ_STATE_H_
#define ORBBLE_LINUX_BLUEZ_STATE_H_

#include <orbbluez/standard/Adapter.h>
#include <orbbluez/standard/Device.h>
#include <orbbluez_legacy/Adapter.h>
#include <orbbluez_legacy/Device.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <thread>

namespace OrbBle {
namespace LinuxBluez {

// These reads only use properties delivered by ObjectManager/PropertiesChanged.
// Calling refresh() here would turn a bounded wait (or a log message) into a
// synchronous D-Bus request with libdbus's much longer default timeout.
template <typename InterfaceT, typename ProxyT>
std::shared_ptr<InterfaceT> CachedInterface(ProxyT* proxy, const char* name) {
    if (proxy == nullptr || !proxy->valid() || !proxy->interface_exists(name)) {
        return nullptr;
    }
    auto interface = std::dynamic_pointer_cast<InterfaceT>(proxy->interface_get(name));
    return interface != nullptr && interface->is_loaded() ? interface : nullptr;
}

inline std::optional<bool> CachedBoolean(OrbDBus::Interface::Property<bool>& property) {
    if (!property.valid()) {
        return std::nullopt;
    }
    return property.get();
}

inline std::optional<bool> CachedBoolean(OrbDBusLegacy::Interface& interface, const char* name) {
    const auto value = interface.property_collect_single(name);
    if (value.type() != OrbDBusLegacy::Holder::Type::BOOLEAN) {
        return std::nullopt;
    }
    return value.get_boolean();
}

inline std::optional<bool> Discovering(OrbBluez::Adapter* adapter) {
    auto interface = CachedInterface<OrbBluez::Adapter1>(adapter, "org.bluez.Adapter1");
    return interface != nullptr ? CachedBoolean(interface->Discovering) : std::nullopt;
}

inline std::optional<bool> Discovering(OrbBluezLegacy::Adapter* adapter) {
    auto interface = CachedInterface<OrbBluezLegacy::Adapter1>(adapter, "org.bluez.Adapter1");
    return interface != nullptr ? CachedBoolean(*interface, "Discovering") : std::nullopt;
}

struct DeviceState {
    std::optional<bool> connected;
    std::optional<bool> services_resolved;
    size_t service_count = 0;
};

inline DeviceState State(OrbBluez::Device* device) {
    DeviceState state;
    if (auto interface = CachedInterface<OrbBluez::Device1>(device, "org.bluez.Device1")) {
        state.connected = CachedBoolean(interface->Connected);
        state.services_resolved = CachedBoolean(interface->ServicesResolved);
        state.service_count = device->children_casted_with_prefix<OrbBluez::Service>("service").size();
    }
    return state;
}

inline DeviceState State(OrbBluezLegacy::Device* device) {
    DeviceState state;
    if (auto interface = CachedInterface<OrbBluezLegacy::Device1>(device, "org.bluez.Device1")) {
        state.connected = CachedBoolean(*interface, "Connected");
        state.services_resolved = CachedBoolean(*interface, "ServicesResolved");
        state.service_count = device->children_casted_with_prefix<OrbBluezLegacy::Service>("service").size();
    }
    return state;
}

template <typename AdapterT>
bool WaitForDiscoveryStop(AdapterT* adapter, std::chrono::milliseconds timeout,
                          std::chrono::milliseconds interval) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        const auto discovering = Discovering(adapter);
        // A missing/invalid property is unknown, rather than evidence of a stopped scan.
        if (discovering.has_value() && !*discovering) {
            return true;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(std::min(deadline - now,
                                           std::chrono::steady_clock::duration(interval)));
    }
}

}  // namespace LinuxBluez
}  // namespace OrbBle

#endif

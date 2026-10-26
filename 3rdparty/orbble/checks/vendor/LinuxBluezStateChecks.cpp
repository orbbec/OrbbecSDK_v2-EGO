#include "LinuxBluezState.h"

#include <future>
#include <iostream>
#include <map>
#include <stdexcept>
#include <vector>

using namespace std::chrono_literals;
namespace Bluez = OrbBle::LinuxBluez;

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void CheckCurrentBackend() {
    // Never initialize this connection. Any accidental synchronous refresh will
    // throw NotInitialized, so these checks need neither BlueZ nor BLE hardware.
    auto connection = std::make_shared<OrbDBus::Connection>(DBUS_BUS_SYSTEM);
    auto adapter = std::make_shared<OrbBluez::Adapter>(connection, "org.bluez", "/org/bluez/hci0");
    adapter->on_registration();
    auto interface = std::dynamic_pointer_cast<OrbBluez::Adapter1>(
        adapter->interface_get("org.bluez.Adapter1"));

    interface->Discovering.set(false);
    Require(Bluez::WaitForDiscoveryStop(adapter.get(), 100ms, 1ms), "Stopped discovery was not recognized.");

    interface->Discovering.set(true);
    std::vector<std::future<bool>> workers;
    for (size_t index = 0; index < 3; ++index) {
        workers.push_back(std::async(std::launch::async, [&]() {
            return Bluez::WaitForDiscoveryStop(adapter.get(), 500ms, 1ms);
        }));
    }
    auto stopped_properties = OrbDBus::Holder::create<std::map<std::string, OrbDBus::Holder>>();
    stopped_properties.dict_append(OrbDBus::Holder::Type::STRING, "Discovering",
                                   OrbDBus::Holder::create<bool>(false));
    interface->handle_properties_changed(stopped_properties,
                                         OrbDBus::Holder::create<std::vector<OrbDBus::Holder>>());
    for (auto& worker : workers) {
        Require(worker.get(), "A parallel connection worker missed the discovery-stop signal.");
    }

    // PropertyBase::invalidate() avoids emitting a D-Bus signal during this offline check.
    interface->Discovering.invalidate();
    Require(!Bluez::Discovering(adapter.get()).has_value(), "Invalid discovery state was treated as false.");
    const auto started_at = std::chrono::steady_clock::now();
    Require(!Bluez::WaitForDiscoveryStop(adapter.get(), 30ms, 100ms), "Unknown discovery state was accepted.");
    Require(std::chrono::steady_clock::now() - started_at < 500ms, "Discovery wait exceeded its bounded timeout.");
    interface->Discovering.set(true);
    Require(!Bluez::WaitForDiscoveryStop(adapter.get(), 10ms, 1ms), "Active discovery was treated as stopped.");

    auto device = std::make_shared<OrbBluez::Device>(connection, "org.bluez", "/org/bluez/hci0/dev_test");
    device->on_registration();
    auto device_interface = std::dynamic_pointer_cast<OrbBluez::Device1>(
        device->interface_get("org.bluez.Device1"));
    device_interface->Connected.set(true);
    device_interface->ServicesResolved.set(true);
    const auto state = Bluez::State(device.get());
    Require(state.connected == true && state.services_resolved == true && state.service_count == 0,
            "Cached device state triggered GATT refresh or returned the wrong state.");
    device_interface->Connected.invalidate();
    Require(!Bluez::State(device.get()).connected.has_value(), "Invalid connection state was not unknown.");
    device_interface->unload();
    Require(!Bluez::State(device.get()).services_resolved.has_value(), "Unloaded interface state was accepted.");
}

void CheckLegacyBackend() {
    auto connection = std::make_shared<OrbDBusLegacy::Connection>(DBUS_BUS_SYSTEM);
    auto adapter = std::make_shared<OrbBluezLegacy::Adapter>(connection, "org.bluez", "/org/bluez/hci0");
    // The legacy proxy creates its interfaces through interfaces_load().
    auto properties = OrbDBusLegacy::Holder::create_dict();
    properties.dict_append(OrbDBusLegacy::Holder::Type::STRING, "Discovering",
                           OrbDBusLegacy::Holder::create_boolean(false));
    auto interfaces = OrbDBusLegacy::Holder::create_dict();
    interfaces.dict_append(OrbDBusLegacy::Holder::Type::STRING, "org.bluez.Adapter1", properties);
    adapter->interfaces_load(interfaces);
    Require(Bluez::WaitForDiscoveryStop(adapter.get(), 100ms, 1ms), "Legacy cached discovery state was not read.");
    auto interface = adapter->interface_get("org.bluez.Adapter1");
    interface->property_modify("Discovering", OrbDBusLegacy::Holder::create_boolean(true));
    Require(!Bluez::WaitForDiscoveryStop(adapter.get(), 10ms, 1ms), "Legacy active discovery was accepted.");
    interface->unload();
    Require(!Bluez::Discovering(adapter.get()).has_value(), "Legacy unloaded discovery state was accepted.");

    auto device = std::make_shared<OrbBluezLegacy::Device>(connection, "org.bluez", "/org/bluez/hci0/dev_test");
    properties = OrbDBusLegacy::Holder::create_dict();
    properties.dict_append(OrbDBusLegacy::Holder::Type::STRING, "Connected",
                           OrbDBusLegacy::Holder::create_boolean(true));
    properties.dict_append(OrbDBusLegacy::Holder::Type::STRING, "ServicesResolved",
                           OrbDBusLegacy::Holder::create_boolean(true));
    interfaces = OrbDBusLegacy::Holder::create_dict();
    interfaces.dict_append(OrbDBusLegacy::Holder::Type::STRING, "org.bluez.Device1", properties);
    device->interfaces_load(interfaces);
    const auto state = Bluez::State(device.get());
    Require(state.connected == true && state.services_resolved == true && state.service_count == 0,
            "Legacy cached device state triggered GATT refresh or returned the wrong state.");
}

}  // namespace

int main() {
    try {
        CheckCurrentBackend();
        CheckLegacyBackend();
        std::cout << "Linux BlueZ state checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

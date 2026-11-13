// Optional live GATT exercise for the native Windows backend.
//
// Usage: NativeBackendGatt <address> [service-uuid characteristic-uuid [subscribe-seconds]]
// Without UUIDs it only connects, lists services and reports the MTU, which is
// enough to validate connect/discovery/teardown against a real device. With
// three extra arguments it also subscribes to notifications for that many
// seconds and reports every received value.

#include "platform/BackendFactory.h"
#include "platform/IBleAdapter.h"
#include "platform/IBlePeripheral.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace orb::ble;

namespace {

void Require(bool value, const char* description) {
    if (!value) throw std::runtime_error(description);
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2) {
            std::cerr << "usage: NativeBackendGatt <address> [service-uuid characteristic-uuid]\n";
            return 2;
        }
        const std::string address = argv[1];
        BackendPtr backend = CreateBackend();
        const OperationContext probe = OperationContext::WithTimeout(std::chrono::seconds(10));
        const std::vector<AdapterPtr> adapters = backend->Adapters(probe);
        Require(!adapters.empty(), "No Bluetooth adapter is available.");

        ScanCallback callback = [](DeviceInfo, PeripheralPtr, ScanEvent) {};
        adapters.front()->StartScan(callback, OperationContext::WithTimeout(std::chrono::seconds(5)));
        std::this_thread::sleep_for(std::chrono::seconds(2));

        PeripheralPtr target;
        for (const PeripheralPtr& peripheral : adapters.front()->ScanResults(probe)) {
            if (peripheral->Info().address == address) {
                target = peripheral;
                break;
            }
        }
        Require(target != nullptr, "The requested address was not present in the scan results.");
        std::cout << "Target: " << target->Info().address << ' ' << target->Info().name
                  << " connectable=" << (target->Info().connectable ? 1 : 0) << '\n';

        target->Connect(OperationContext::WithTimeout(std::chrono::seconds(30)));
        Require(target->IsConnected(), "Connect completed without a connection.");
        std::cout << "Connected. MTU=" << target->GetMtu(OperationContext::WithTimeout(std::chrono::seconds(10)))
                  << '\n';

        const std::vector<ServiceInfo> services =
            target->Services(OperationContext::WithTimeout(std::chrono::seconds(20)));
        std::cout << "Services: " << services.size() << '\n';
        for (const ServiceInfo& service : services) {
            std::cout << "  " << service.uuid << " characteristics=" << service.characteristics.size() << '\n';
            for (const CharacteristicInfo& characteristic : service.characteristics) {
                std::cout << "    " << characteristic.id.characteristic_uuid
                          << " read=" << (characteristic.can_read ? 1 : 0)
                          << " write=" << (characteristic.can_write_request ? 1 : 0)
                          << " write_no_response=" << (characteristic.can_write_command ? 1 : 0)
                          << " notify=" << (characteristic.can_notify ? 1 : 0)
                          << " indicate=" << (characteristic.can_indicate ? 1 : 0) << '\n';
            }
        }

        if (argc >= 4) {
            const CharacteristicId id{argv[2], argv[3]};
            if (argc >= 5) {
                const int seconds = std::atoi(argv[4]) > 0 ? std::atoi(argv[4]) : 5;
                std::atomic<int> received(0);
                ValueCallback on_value = [&received](Bytes payload) {
                    std::cout << "Notify " << payload.size() << " bytes:";
                    for (std::size_t index = 0; index < payload.size(); ++index)
                        std::cout << ' ' << static_cast<unsigned int>(payload[index]);
                    std::cout << '\n';
                    received.fetch_add(1);
                };
                target->Subscribe(id, SubscriptionMode::Notification, on_value,
                                  OperationContext::WithTimeout(std::chrono::seconds(10)));
                std::cout << "Subscribed for " << seconds << " seconds.\n" << std::flush;
                std::this_thread::sleep_for(std::chrono::seconds(seconds));
                target->Unsubscribe(id);
                std::cout << "Notifications received: " << received.load() << '\n';
            } else {
                const Bytes value = target->Read(id, OperationContext::WithTimeout(std::chrono::seconds(10)));
                std::cout << "Read " << value.size() << " bytes:";
                for (std::size_t index = 0; index < value.size(); ++index)
                    std::cout << ' ' << static_cast<unsigned int>(value[index]);
                std::cout << '\n';
            }
        }

        adapters.front()->StopScan();
        target->Disconnect();
        Require(!target->IsConnected(), "Disconnect left the device connected.");
        std::cout << "Native Windows GATT check passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Native Windows GATT check failed: " << error.what() << '\n';
        return 1;
    }
}
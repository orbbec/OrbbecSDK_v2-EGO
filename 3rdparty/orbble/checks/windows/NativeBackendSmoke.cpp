// Runtime smoke check for the self-developed Windows backend.
//
// It never requires Bluetooth hardware: on a machine without a radio the backend
// must report "unavailable" and zero adapters instead of throwing or hanging.
// Set ORBBLE_WINDOWS_LIVE_SCAN=1 to also exercise a short live scan.

#include "platform/BackendFactory.h"
#include "platform/IBleAdapter.h"

#include <windows.h>

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

using namespace orb::ble;

namespace {

void Require(bool value, const char* description) {
    if (!value) throw std::runtime_error(description);
}

bool LiveScanEnabled() {
    char value[8] = {0};
    const DWORD length = ::GetEnvironmentVariableA("ORBBLE_WINDOWS_LIVE_SCAN", value, sizeof(value));
    return length == 1 && value[0] == '1';
}

}  // namespace

int main() {
    try {
        BackendPtr backend = CreateBackend();
        Require(backend != nullptr, "Backend factory returned null.");
        Require(backend->Name() == "windows", "Backend factory did not select the native Windows backend.");

        const OperationContext probe = OperationContext::WithTimeout(std::chrono::seconds(10));
        const bool available = backend->BluetoothAvailable(probe);
        std::cout << "Bluetooth available: " << (available ? "yes" : "no") << '\n';

        const std::vector<AdapterPtr> adapters = backend->Adapters(probe);
        Require(adapters.size() <= 1, "Windows backend must expose at most one default adapter.");
        std::cout << "Adapters: " << adapters.size() << '\n';

        for (const AdapterPtr& adapter : adapters) {
            Require(adapter != nullptr, "Adapter list contains a null entry.");
            const AdapterInfo info = adapter->Info();
            Require(!info.id.empty(), "Adapter identity is empty.");
            std::cout << "Adapter: id=" << info.id << " name=" << info.name << " address=" << info.address << '\n';
            const OperationContext power = OperationContext::WithTimeout(std::chrono::seconds(10));
            std::cout << "Adapter powered: " << (adapter->IsPowered(power) ? "yes" : "no") << '\n';
        }

        if (LiveScanEnabled() && available && !adapters.empty()) {
            ScanCallback callback = [](DeviceInfo device, PeripheralPtr, ScanEvent event) {
                std::cout << (event == ScanEvent::Found ? "found " : "updated ") << device.address << ' '
                          << device.name << " rssi=" << device.rssi << '\n';
            };
            const OperationContext scan = OperationContext::WithTimeout(std::chrono::seconds(5));
            adapters.front()->StartScan(callback, scan);
            bool scanning = false;
            for (int attempt = 0; attempt < 100 && !scanning; ++attempt) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                scanning = adapters.front()->IsScanning();
            }
            std::cout << "Scan active: " << (scanning ? "yes" : "no") << '\n';
            std::this_thread::sleep_for(std::chrono::seconds(3));
            adapters.front()->StopScan();
            std::cout << "Scan active after stop: " << (adapters.front()->IsScanning() ? "yes" : "no") << '\n';
            const std::vector<PeripheralPtr> results = adapters.front()->ScanResults(scan);
            std::cout << "Scan results: " << results.size() << '\n';
        }

        std::cout << "Windows native backend smoke check passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Windows native backend smoke check failed: " << error.what() << '\n';
        return 1;
    }
}
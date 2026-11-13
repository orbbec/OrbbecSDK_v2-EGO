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

// Without hardware BlueZ still answers, so the backend must report either zero
// adapters or a powered/unpowered adapter, never hang and never crash.
// ORBBLE_LINUX_LIVE_SCAN=1 performs a real 3 second scan.
int main() {
    try {
        BackendPtr backend = CreateBackend();
        Require(backend->Name() == "linux", "The backend is not the Linux implementation.");

        const OperationContext probe = OperationContext::WithTimeout(std::chrono::seconds(10));
        const bool available = backend->BluetoothAvailable(probe);
        std::cout << "Bluetooth available: " << (available ? 1 : 0) << '\n';

        const std::vector<AdapterPtr> adapters = backend->Adapters(probe);
        std::cout << "Adapters: " << adapters.size() << '\n';
        if (adapters.empty()) {
            std::cout << "Linux native backend smoke passed without an adapter.\n";
            return 0;
        }

        const char* live = std::getenv("ORBBLE_LINUX_LIVE_SCAN");
        if (live == nullptr || std::string(live) != "1") {
            std::cout << "Linux native backend smoke passed. Set ORBBLE_LINUX_LIVE_SCAN=1 for a live scan.\n";
            return 0;
        }

        std::atomic<int> found(0);
        ScanCallback callback = [&found](DeviceInfo, PeripheralPtr, ScanEvent) { found.fetch_add(1); };
        adapters.front()->StartScan(callback, OperationContext::WithTimeout(std::chrono::seconds(5)));
        std::this_thread::sleep_for(std::chrono::seconds(3));
        adapters.front()->StopScan();
        Require(!adapters.front()->IsScanning(), "StopScan left the adapter scanning.");
        std::cout << "Live scan callbacks: " << found.load()
                  << ", results: " << adapters.front()->ScanResults(probe).size() << '\n';
        std::cout << "Linux native backend live scan passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Linux native backend smoke failed: " << error.what() << '\n';
        return 1;
    }
}
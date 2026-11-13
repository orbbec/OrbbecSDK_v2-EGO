#include "platform/android/AndroidSupport.h"

#include <iostream>
#include <stdexcept>

using namespace orb::ble;
namespace android_support = orb::ble::android_support;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

int main() {
    try {
        Require(android_support::NormalizeUuid("ffe0") == "0000ffe0-0000-1000-8000-00805f9b34fb",
                "Short UUID normalization failed.");
        Require(android_support::FormatAddress("aa:bb:cc:dd:ee:ff") == "AA:BB:CC:DD:EE:FF",
                "Address formatting failed.");
        Require(android_support::MapGattStatus(133) == ErrorCode::OperationFailed,
                "Android GATT status mapping failed.");
        std::vector<ServiceInfo> services;
        Require(android_support::DecodeServicesPayload(
                    "0000ffe0-0000-1000-8000-00805f9b34fb|0000ff03-0000-1000-8000-00805f9b34fb|26\n",
                    &services),
                "Android services payload decoding failed.");
        Require(services.size() == 1 && services[0].characteristics.size() == 1,
                "Android service payload was not grouped.");
        Require(services[0].characteristics[0].can_write_command &&
                services[0].characteristics[0].can_notify,
                "Android characteristic property bits were decoded incorrectly.");
        std::cout << "Android support checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Android support checks failed: " << error.what() << '\n';
        return 1;
    }
}
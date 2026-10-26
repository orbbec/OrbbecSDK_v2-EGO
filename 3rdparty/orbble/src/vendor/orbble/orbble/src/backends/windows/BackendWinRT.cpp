#include "BackendWinRT.h"

#include "AdapterWindows.h"
#include "CommonUtils.h"

#include "winrt/Windows.Devices.Bluetooth.h"
#include "winrt/Windows.Devices.Enumeration.h"
#include "winrt/Windows.Devices.Radios.h"
#include "winrt/Windows.Foundation.Collections.h"

#include "orbble/Config.h"
#include "LoggingInternal.h"
#include "Utils.h"
#include "MtaManager.h"

#include <exception>

namespace OrbBle {

using namespace OrbBle::WinRT;

std::shared_ptr<BackendBase> BACKEND_WINDOWS() { return BackendWinRT::get(); }

BackendWinRT::BackendWinRT(buildToken) {
    if (Config::WinRT::experimental_reinitialize_winrt_apartment_on_main_thread) {
        initialize_winrt();
    }
 }

bool BackendWinRT::bluetooth_enabled() {
    return MtaManager::get().execute_sync<bool>([this]() {
        bool enabled = false;
        auto radio_collection = async_get(Radio::GetRadiosAsync());
        for (uint32_t i = 0; i < radio_collection.Size(); i++) {
            auto radio = radio_collection.GetAt(i);

            // The Windows radio collection can briefly contain an empty item
            // while the Bluetooth service is starting or restarting.
            if (!radio) {
                continue;
            }

            // Skip non-bluetooth radios
            if (radio.Kind() != RadioKind::Bluetooth) {
                continue;
            }

            // Assume that bluetooth is enabled if any of the radios are enabled
            if (radio.State() == RadioState::On) {
                enabled = true;
                break;
            }
        }

        return enabled;
    });
}

SharedPtrVector<AdapterBase> BackendWinRT::adapters() {
    return MtaManager::get().execute_sync<SharedPtrVector<AdapterBase>>([this]() {
        auto device_selector = BluetoothAdapter::GetDeviceSelector();
        auto device_information_collection = async_get(
            Devices::Enumeration::DeviceInformation::FindAllAsync(device_selector));

        SharedPtrVector<AdapterBase> adapter_list;
        for (uint32_t i = 0; i < device_information_collection.Size(); i++) {
            auto dev_info = device_information_collection.GetAt(i);
            if (!dev_info) {
                continue;
            }

            const std::string device_id = winrt::to_string(dev_info.Id());
            if (device_id.empty()) {
                ORBBLE_LOG_WARN("Skipping Windows Bluetooth adapter with an empty device ID.");
                continue;
            }

            try {
                adapter_list.push_back(std::make_shared<AdapterWindows>(device_id));
            } catch (const std::exception& ex) {
                // Adapter enumeration is inherently racy with Windows radio
                // plug/unplug and service restart events. Keep usable adapters
                // instead of failing the complete scan for one stale entry.
                ORBBLE_LOG_WARN(fmt::format("Skipping unavailable Windows Bluetooth adapter '{}': {}", device_id,
                                                ex.what()));
            } catch (...) {
                ORBBLE_LOG_WARN(
                    fmt::format("Skipping unavailable Windows Bluetooth adapter '{}': unknown error", device_id));
            }
        }
        return adapter_list;
    });
}

std::string BackendWinRT::identifier() const noexcept { return "WinRT"; }

};  // namespace OrbBle

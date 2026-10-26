// This weird pragma is required for the compiler to properly include the necessary namespaces.
#pragma comment(lib, "windowsapp")
#include "AdapterWindows.h"
#include "BackendWinRT.h"

#include "BuilderBase.h"
#include "CommonUtils.h"
#include "LoggingInternal.h"
#include "PeripheralWindows.h"
#include "Utils.h"
#include "MtaManager.h"

#include "winrt/Windows.Devices.Bluetooth.h"
#include "winrt/Windows.Devices.Radios.h"
#include "winrt/Windows.Devices.Enumeration.h"
#include "winrt/Windows.Foundation.Collections.h"
#include "winrt/Windows.Foundation.h"
#include "winrt/base.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#include <chrono>
#include <thread>
#include <orbble/Config.h>

#if defined(_MSC_VER)
#include <Windows.h>
#endif

using namespace OrbBle;
using namespace OrbBle::WinRT;
using namespace std::chrono_literals;

namespace {

const char* scanner_received_stage_text(unsigned long stage) {
    switch (stage) {
        case 1:
            return "event-args";
        case 2:
            return "advertisement";
        case 3:
            return "address";
        case 4:
            return "basic-fields";
        case 5:
            return "tx-power";
        case 6:
            return "manufacturer-collection";
        case 7:
            return "manufacturer-entry";
        case 8:
            return "data-sections-collection";
        case 9:
            return "data-section-entry";
        case 10:
            return "service-uuids";
        case 11:
            return "peripheral-update";
        default:
            return "callback-entry";
    }
}

BluetoothAdapter LoadAdapter(const std::string& device_id) {
    auto adapter = async_get(BluetoothAdapter::FromIdAsync(winrt::to_hstring(device_id)));
    if (!adapter) {
        throw OrbBle::Exception::OperationFailed("Windows returned a null Bluetooth adapter.");
    }
    return adapter;
}

Radio LoadRadio(const BluetoothAdapter& adapter) {
    auto radio = async_get(adapter.GetRadioAsync());
    if (!radio) {
        throw OrbBle::Exception::OperationFailed("Windows returned a null Bluetooth radio.");
    }
    return radio;
}

}  // namespace

AdapterWindows::AdapterWindows(std::string device_id)
    : adapter_(LoadAdapter(device_id)), radio_(LoadRadio(adapter_)) {
    // IMPORTANT NOTE: This function must be executed in the MTA context. In this case, this is managed by the BackendWinRT class.
    auto device_information = async_get(
        Devices::Enumeration::DeviceInformation::CreateFromIdAsync(winrt::to_hstring(device_id)));
    if (!device_information) {
        throw OrbBle::Exception::OperationFailed("Windows returned null adapter device information.");
    }
    identifier_ = winrt::to_string(device_information.Name());

    // Configure the scanner object
    scanner_ = Advertisement::BluetoothLEAdvertisementWatcher();

    // Register member functions directly as callback handlers. Roll back any
    // partially registered handlers if a WinRT registration call fails.
    try {
        radio_state_changed_token_ = radio_.StateChanged({this, &AdapterWindows::on_power_state_changed});
        scanner_stopped_token_ = scanner_.Stopped({this, &AdapterWindows::_on_scanner_stopped});
        scanner_received_token_ = scanner_.Received({this, &AdapterWindows::_on_scanner_received});
    } catch (...) {
        if (scanner_received_token_) {
            scanner_.Received(scanner_received_token_);
        }
        if (scanner_stopped_token_) {
            scanner_.Stopped(scanner_stopped_token_);
        }
        if (radio_state_changed_token_) {
            radio_.StateChanged(radio_state_changed_token_);
        }
        throw;
    }
}

AdapterWindows::~AdapterWindows() {
    _callback_on_scan_stop.unload();
    scan_is_active_ = false;

    try {
        MtaManager::get().execute_sync([this]() {
            scanner_.Stop();

            if (scanner_received_token_) {
                scanner_.Received(scanner_received_token_);
            }

            if (scanner_stopped_token_) {
                scanner_.Stopped(scanner_stopped_token_);
            }

            if (radio_state_changed_token_) {
                radio_.StateChanged(radio_state_changed_token_);
            }
        });
    } catch (...) {
        // Destruction must not turn a recoverable WinRT teardown failure into
        // std::terminate. The callbacks are still drained below.
    }

    // Stop/unregister above prevents new callbacks. This barrier waits for a
    // callback already executing on a WinRT thread to finish before members
    // referenced by that callback are destroyed.
    std::lock_guard<std::mutex> callback_guard(callback_lifetime_mutex_);
}

// FIXME: this should return wether this particular adapter is enabled, not if any adapter is enabled.
bool AdapterWindows::bluetooth_enabled() { return BackendWinRT::get()->bluetooth_enabled(); }

void* AdapterWindows::underlying() const { return reinterpret_cast<void*>(const_cast<BluetoothAdapter*>(&adapter_)); }

std::string AdapterWindows::identifier() { return identifier_; }

BluetoothAddress AdapterWindows::address() {
    return MtaManager::get().execute_sync<BluetoothAddress>([this]() {
        return _mac_address_to_str(adapter_.BluetoothAddress());
    });
}

void AdapterWindows::power_on() {
    MtaManager::get().execute_sync([this]() { async_get(radio_.SetStateAsync(RadioState::On)); });
}

void AdapterWindows::power_off() {
    MtaManager::get().execute_sync([this]() { async_get(radio_.SetStateAsync(RadioState::Off)); });
}

bool AdapterWindows::is_powered() {
    return MtaManager::get().execute_sync<bool>([this]() { return radio_.State() == RadioState::On; });
}

void AdapterWindows::scan_start() {
    // Wait for any pending deferred disconnects
    if (OrbBle::Config::WinRT::use_deferred_disconnect) {
        auto start_time = std::chrono::steady_clock::now();
        constexpr auto max_wait = std::chrono::seconds(5);

        while (std::chrono::steady_clock::now() - start_time < max_wait) {
            bool any_pending = false;
            {
                std::lock_guard<std::mutex> lock(scan_update_mutex_);
                for (const auto& [address, peripheral] : peripherals_) {
                    if (auto win_peripheral = std::dynamic_pointer_cast<PeripheralWindows>(peripheral)) {
                        if (win_peripheral->is_disconnect_pending()) {
                            any_pending = true;
                            break;
                        }
                    }
                }
            }
            if (!any_pending) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }

    {
        std::lock_guard<std::mutex> lock(scan_update_mutex_);
        this->seen_peripherals_.clear();
    }

    MtaManager::get().execute_sync([this]() {
        try {
            scanner_.ScanningMode(Advertisement::BluetoothLEScanningMode::Active);
            // Set the flag before Start() because some Windows stacks can
            // deliver the first advertisement synchronously from Start().
            scan_is_active_ = true;
            scanner_.Start();
        } catch (...) {
            scan_is_active_ = false;
            throw;
        }
    });

    std::function<void()> callback;
    {
        std::lock_guard<std::mutex> callback_guard(callback_lifetime_mutex_);
        callback = _callback_on_scan_start.snapshot();
    }
    SAFE_CALLBACK_CALL(callback);
}

void AdapterWindows::scan_stop() {
    MtaManager::get().execute_sync([this]() {
        scanner_.Stop();
    });

    std::unique_lock<std::mutex> lock(scan_stop_mutex_);
    if (scan_stop_cv_.wait_for(lock, 1s, [this] { return !this->scan_is_active_; })) {
        // Scan stopped
    } else {
        // Scan did not stop, this can be because some other process
        // is using the adapter.
    }
}

void AdapterWindows::scan_for(int timeout_ms) {
    scan_start();
    std::this_thread::sleep_for(std::chrono::milliseconds(timeout_ms));
    scan_stop();
}

bool AdapterWindows::scan_is_active() { return scan_is_active_; }

SharedPtrVector<PeripheralBase> AdapterWindows::scan_get_results() {
    std::lock_guard<std::mutex> lock(scan_update_mutex_);
    return Util::values(seen_peripherals_);
}

SharedPtrVector<PeripheralBase> AdapterWindows::get_paired_peripherals() {
    const winrt::hstring aqs_filter = BluetoothLEDevice::GetDeviceSelectorFromPairingState(true);
    return _get_peripherals_from_selector(aqs_filter);
}

SharedPtrVector<PeripheralBase> AdapterWindows::get_connected_peripherals() {
    const winrt::hstring aqs_filter =
        BluetoothLEDevice::GetDeviceSelectorFromConnectionStatus(BluetoothConnectionStatus::Connected);
    return _get_peripherals_from_selector(aqs_filter);
}

SharedPtrVector<PeripheralBase> AdapterWindows::_get_peripherals_from_selector(const winrt::hstring& aqs_filter) {
    return MtaManager::get().execute_sync<SharedPtrVector<PeripheralBase>>([this, aqs_filter]() {
        SharedPtrVector<PeripheralBase> peripherals;
        auto dev_info_collection = async_get(Devices::Enumeration::DeviceInformation::FindAllAsync(aqs_filter));

        std::lock_guard<std::mutex> lock(scan_update_mutex_);
        for (const auto& dev_info : dev_info_collection) {
            std::string device_id = winrt::to_string(dev_info.Id());
            BluetoothAddress address = _bluetooth_address_from_id(device_id);
            if (address.empty()) {
                ORBBLE_LOG_WARN(
                    fmt::format("Skipping Bluetooth LE device ID without a usable address: {}", device_id));
                continue;
            }

            if (this->peripherals_.count(address) == 0) {
                advertising_data_t advertising_data{};
                advertising_data.identifier = winrt::to_string(dev_info.Name());
                advertising_data.mac_address = address;
                advertising_data.address_type = BluetoothAddressType::UNSPECIFIED;
                advertising_data.connectable = true;
                advertising_data.rssi = INT16_MIN;
                advertising_data.tx_power = INT16_MIN;

                auto base_peripheral = _make_peripheral(advertising_data);
                this->peripherals_.insert(std::make_pair(address, base_peripheral));
            }

            peripherals.push_back(this->peripherals_.at(address));
        }
        return peripherals;
    });
}

// Private functions

std::shared_ptr<PeripheralWindows> AdapterWindows::_make_peripheral(advertising_data_t data) {
    return std::make_shared<PeripheralWindows>(data);
}

void AdapterWindows::_scan_stopped_callback() {
    std::function<void()> callback;
    {
        std::lock_guard<std::mutex> callback_guard(callback_lifetime_mutex_);
        {
            std::lock_guard<std::mutex> lock(scan_update_mutex_);
            scan_is_active_ = false;
            scan_stop_cv_.notify_all();
        }
        callback = _callback_on_scan_stop.snapshot();
    }

    SAFE_CALLBACK_CALL(callback);
}

void AdapterWindows::_scan_received_callback(advertising_data_t data, ScanCallbackResult* callback_result) {
    {
        std::lock_guard<std::mutex> lock(scan_update_mutex_);
        if (!scan_is_active_) {
            return;
        }

        if (this->peripherals_.count(data.mac_address) == 0) {
            // If the incoming peripheral has never been seen before, create and save a reference to it.
            auto base_peripheral = _make_peripheral(data);
            this->peripherals_.insert(std::make_pair(data.mac_address, base_peripheral));
        }

        // Update the received advertising data.
        auto base_peripheral = this->peripherals_.at(data.mac_address);
        base_peripheral->update_advertising_data(data);

        // Convert the base object into an external-facing Peripheral object.
        callback_result->peripheral = Factory::build(base_peripheral);

        // Check if the device has been seen before, to forward the correct call to the user.
        const bool is_new = this->seen_peripherals_.count(data.mac_address) == 0;
        if (is_new) {
            // Store it in our table of seen peripherals.
            this->seen_peripherals_.insert(std::make_pair(data.mac_address, base_peripheral));
        }
        callback_result->callback =
            is_new ? _callback_on_scan_found.snapshot() : _callback_on_scan_updated.snapshot();
    }
}

void AdapterWindows::on_power_state_changed(Radio const& sender, Foundation::IInspectable const&) {
    std::function<void()> callback;
    {
        std::lock_guard<std::mutex> callback_guard(callback_lifetime_mutex_);
        const auto state = sender.State();
        if (state == RadioState::On) {
            callback = _callback_on_power_on.snapshot();
        } else if (state == RadioState::Off) {
            callback = _callback_on_power_off.snapshot();
        }
    }
    SAFE_CALLBACK_CALL(callback);
}

void AdapterWindows::_on_scanner_stopped(
    const Advertisement::BluetoothLEAdvertisementWatcher& watcher,
    const Advertisement::BluetoothLEAdvertisementWatcherStoppedEventArgs args) {
    // This callback is already in the MTA context as it's called by WinRT
    _scan_stopped_callback();
}

void AdapterWindows::_on_scanner_received(
    const Advertisement::BluetoothLEAdvertisementWatcher& watcher,
    const Advertisement::BluetoothLEAdvertisementReceivedEventArgs args) {
    ScanCallbackResult callback_result;
    {
        std::lock_guard<std::mutex> callback_guard(callback_lifetime_mutex_);

        try {
            unsigned long exception_code = 0;
            void* exception_address = nullptr;
            unsigned long processing_stage = 0;
            if (!this->_on_scanner_received_guarded(watcher, args, &exception_code, &exception_address,
                                                    &processing_stage, &callback_result)) {
                void* module_base = nullptr;
                std::uintptr_t module_offset = 0;
#if defined(_MSC_VER)
                MEMORY_BASIC_INFORMATION memory_info{};
                if (VirtualQuery(exception_address, &memory_info, sizeof(memory_info)) != 0) {
                    module_base = memory_info.AllocationBase;
                    module_offset = reinterpret_cast<std::uintptr_t>(exception_address) -
                                    reinterpret_cast<std::uintptr_t>(module_base);
                }
#endif
                ORBBLE_LOG_ERROR(fmt::format(
                    "Suppressed structured exception in BLE scan callback. code=0x{:08X} address={} module_base={} "
                    "module_offset=0x{:X} stage={} ({})",
                    exception_code, exception_address, module_base, module_offset, processing_stage,
                    scanner_received_stage_text(processing_stage)));
            }
        } catch (const std::exception& ex) {
            ORBBLE_LOG_ERROR(
                fmt::format("Suppressed exception in BLE scan callback. message={}", ex.what()));
        } catch (...) {
            ORBBLE_LOG_ERROR("Suppressed unknown or structured exception in BLE scan callback.");
        }
    }

    // The copied callback no longer references this adapter, so application
    // code can stop scanning or release the adapter without a lock inversion.
    SAFE_CALLBACK_CALL(callback_result.callback, callback_result.peripheral);
}

bool AdapterWindows::_on_scanner_received_guarded(
    const Advertisement::BluetoothLEAdvertisementWatcher& watcher,
    const Advertisement::BluetoothLEAdvertisementReceivedEventArgs& args,
    unsigned long* out_exception_code,
    void** out_exception_address,
    unsigned long* processing_stage,
    ScanCallbackResult* callback_result) {
#if defined(_MSC_VER)
    __try {
        this->_on_scanner_received_impl(watcher, args, processing_stage, callback_result);
        return true;
    } __except ((*out_exception_code = static_cast<unsigned long>(GetExceptionCode()),
                 *out_exception_address = GetExceptionInformation()->ExceptionRecord->ExceptionAddress,
                 *out_exception_code == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER
                                                                   : EXCEPTION_CONTINUE_SEARCH)) {
        return false;
    }
#else
    this->_on_scanner_received_impl(watcher, args, processing_stage, callback_result);
    return true;
#endif
}

void AdapterWindows::_on_scanner_received_impl(
    const Advertisement::BluetoothLEAdvertisementWatcher& watcher,
    const Advertisement::BluetoothLEAdvertisementReceivedEventArgs& args,
    unsigned long* processing_stage,
    ScanCallbackResult* callback_result) {
    // This callback is already in the MTA context as it's called by WinRT.
    *processing_stage = 1;
    if (!args) {
        ORBBLE_LOG_WARN("Skipping BLE advertisement because the WinRT event args are null.");
        return;
    }

    *processing_stage = 2;
    const auto advertisement = args.Advertisement();
    if (!advertisement) {
        ORBBLE_LOG_WARN("Skipping BLE advertisement with a null WinRT advertisement payload.");
        return;
    }

    advertising_data_t data;
    *processing_stage = 3;
    data.mac_address = _mac_address_to_str(args.BluetoothAddress());
    // Some Windows Bluetooth stacks return a null COM interface for BluetoothAddressType().
    // The Windows connection path only needs the numeric address, so use the compatible fallback.
    data.address_type = OrbBle::BluetoothAddressType::UNSPECIFIED;

    *processing_stage = 4;
    data.identifier = winrt::to_string(advertisement.LocalName());
    const auto advertisement_type = args.AdvertisementType();
    data.connectable = advertisement_type == Advertisement::BluetoothLEAdvertisementType::ConnectableUndirected ||
                       advertisement_type == Advertisement::BluetoothLEAdvertisementType::ConnectableDirected;
    data.rssi = args.RawSignalStrengthInDBm();

    // IsConnectable(), BluetoothAddressType(), and TransmitPowerLevelInDBm() use a newer
    // event-args interface that is unavailable on some Windows Bluetooth stacks.
    data.tx_power = INT16_MIN;

    // Parse manufacturer data
    *processing_stage = 6;
    const auto manufacturer_data = advertisement.ManufacturerData();
    if (!manufacturer_data) {
        ORBBLE_LOG_WARN("Skipping BLE manufacturer data parsing because the WinRT collection is null.");
    } else {
        for (const auto& item : manufacturer_data) {
            *processing_stage = 7;
            if (!item) {
                ORBBLE_LOG_WARN("Skipping BLE manufacturer data entry because the WinRT item is null.");
                continue;
            }
            try {
                const uint16_t company_id = item.CompanyId();
                ByteArray manufacturer_data_buffer = ibuffer_to_bytearray(item.Data());
                data.manufacturer_data[company_id] = manufacturer_data_buffer;
            } catch (const winrt::hresult_error& ex) {
                ORBBLE_LOG_WARN(
                    fmt::format("Failed to read BLE manufacturer data entry. hr={} message={}",
                                hresult_to_string(ex.code()), winrt::to_string(ex.message())));
            }
        }
    }

    // Parse service data.
    *processing_stage = 8;
    const auto& sections = advertisement.DataSections();
    if (!sections) {
        ORBBLE_LOG_WARN("Skipping BLE service data parsing because the WinRT data-sections collection is null.");
    } else {
        for (const auto& section : sections) {
            *processing_stage = 9;
            if (!section) {
                ORBBLE_LOG_WARN("Skipping BLE service data entry because the WinRT section is null.");
                continue;
            }
            ByteArray section_data_buffer;
            uint8_t section_type = 0;
            try {
                section_data_buffer = ibuffer_to_bytearray(section.Data());
                section_type = section.DataType();
            } catch (const winrt::hresult_error& ex) {
                ORBBLE_LOG_WARN(
                    fmt::format("Failed to read BLE service data section. hr={} message={}",
                                hresult_to_string(ex.code()), winrt::to_string(ex.message())));
                continue;
            }
            const size_t section_size = section_data_buffer.size();

            std::string service_uuid;
            ByteArray service_data;

            if (section_type == Advertisement::BluetoothLEAdvertisementDataTypes::ServiceData128BitUuids()) {
                if (section_size < 16) {
                    ORBBLE_LOG_WARN(
                        fmt::format("Skipping malformed 128-bit BLE service data section. payload_len={}", section_size));
                    continue;
                }
                service_uuid = fmt::format(
                    "{:02x}{:02x}{:02x}{:02x}-{:02x}{:02x}-{:02x}{:02x}-{:02x}{:02x}-"
                    "{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}",
                    (uint8_t)section_data_buffer[15], (uint8_t)section_data_buffer[14],
                    (uint8_t)section_data_buffer[13], (uint8_t)section_data_buffer[12],
                    (uint8_t)section_data_buffer[11], (uint8_t)section_data_buffer[10],
                    (uint8_t)section_data_buffer[9], (uint8_t)section_data_buffer[8],
                    (uint8_t)section_data_buffer[7], (uint8_t)section_data_buffer[6],
                    (uint8_t)section_data_buffer[5], (uint8_t)section_data_buffer[4],
                    (uint8_t)section_data_buffer[3], (uint8_t)section_data_buffer[2],
                    (uint8_t)section_data_buffer[1], (uint8_t)section_data_buffer[0]);
                service_data = section_data_buffer.slice_from(16);
            }

            else if (section_type ==
                        Advertisement::BluetoothLEAdvertisementDataTypes::ServiceData32BitUuids()) {
                if (section_size < 4) {
                    ORBBLE_LOG_WARN(
                        fmt::format("Skipping malformed 32-bit BLE service data section. payload_len={}", section_size));
                    continue;
                }
                service_uuid = fmt::format("{:02x}{:02x}{:02x}{:02x}-0000-1000-8000-00805f9b34fb",
                                            (uint8_t)section_data_buffer[3], (uint8_t)section_data_buffer[2],
                                            (uint8_t)section_data_buffer[1], (uint8_t)section_data_buffer[0]);
                service_data = section_data_buffer.slice_from(4);
            } else if (section_type ==
                        Advertisement::BluetoothLEAdvertisementDataTypes::ServiceData16BitUuids()) {
                if (section_size < 2) {
                    ORBBLE_LOG_WARN(
                        fmt::format("Skipping malformed 16-bit BLE service data section. payload_len={}", section_size));
                    continue;
                }
                service_uuid = fmt::format("0000{:02x}{:02x}-0000-1000-8000-00805f9b34fb",
                                            (uint8_t)section_data_buffer[1], (uint8_t)section_data_buffer[0]);
                service_data = section_data_buffer.slice_from(2);
            } else {
                continue;
            }

            data.service_data.emplace(std::make_pair(service_uuid, service_data));
        }
    }

    // Parse service uuids
    *processing_stage = 10;
    const auto service_data = advertisement.ServiceUuids();
    if (!service_data) {
        ORBBLE_LOG_WARN("Skipping BLE service UUID parsing because the WinRT service-UUID collection is null.");
    } else {
        for (const auto& service_guid : service_data) {
            std::string service_uuid = guid_to_uuid(service_guid);
            data.service_data.emplace(std::make_pair(service_uuid, ByteArray()));
        }
    }

    *processing_stage = 11;
    this->_scan_received_callback(data, callback_result);
}

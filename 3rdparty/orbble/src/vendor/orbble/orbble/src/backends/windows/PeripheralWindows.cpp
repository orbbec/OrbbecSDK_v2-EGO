// This weird pragma is required for the compiler to properly include the necessary namespaces.
#pragma comment(lib, "windowsapp")

#include "PeripheralWindows.h"
#include "CommonUtils.h"
#include "Utils.h"
#include "MtaManager.h"
#include "BackendWinRT.h"

#include "../common/CharacteristicBase.h"
#include "../common/DescriptorBase.h"
#include "../common/ServiceBase.h"
#include "orbble/Characteristic.h"
#include "orbble/Descriptor.h"
#include "orbble/Service.h"

#include <orbble/Exceptions.h>
#include <orbble/Config.h>

#include "winrt/Windows.Foundation.Collections.h"
#include "winrt/Windows.Foundation.h"
#include "winrt/Windows.Devices.Enumeration.h"
#include "winrt/Windows.Storage.Streams.h"
#include "winrt/base.h"

#include <iostream>
#include <atomic>

using namespace OrbBle;
using namespace OrbBle::WinRT;
using namespace std::chrono_literals;

namespace {

const char* CacheModeName(BluetoothCacheMode cache_mode) {
    return cache_mode == BluetoothCacheMode::Cached ? "cached" : "uncached";
}


uint64_t ElapsedMilliseconds(std::chrono::steady_clock::time_point started_at,
                             std::chrono::steady_clock::time_point finished_at = std::chrono::steady_clock::now()) {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(finished_at - started_at).count());
}

std::atomic<uint64_t> g_gatt_io_id{1};

class GattIoTrace {
public:
    GattIoTrace(const char* operation, const std::string& address, const BluetoothUUID& characteristic,
                std::chrono::steady_clock::time_point queued_at, const std::string& command = "")
        : id_(g_gatt_io_id.fetch_add(1)), operation_(operation), address_(address),
          characteristic_(characteristic), started_(std::chrono::steady_clock::now()) {
        enabled_ = OrbBle::Logging::Logger::get()->get_level() >= OrbBle::Logging::Level::Verbose;
        if (!enabled_) return;
        ORBBLE_LOG_INFO(fmt::format(
            "Windows BLE GATT I/O id={} stage=begin operation={} address={} characteristic={} command={} mta_queue_ms={}",
            id_, operation_, address_, characteristic_, command, ElapsedMilliseconds(queued_at, started_)));
    }

    ~GattIoTrace() {
        if (enabled_ && !finished_) {
            try {
                ORBBLE_LOG_INFO(fmt::format(
                    "Windows BLE GATT I/O id={} stage=exception operation={} address={} elapsed_ms={}",
                    id_, operation_, address_, ElapsedMilliseconds(started_)));
            } catch (...) {
                // Diagnostics must not replace an exception from the GATT operation.
            }
        }
    }

    void Finish(int status, size_t bytes) {
        finished_ = true;
        if (!enabled_) return;
        ORBBLE_LOG_INFO(fmt::format(
            "Windows BLE GATT I/O id={} stage=complete operation={} address={} status={} bytes={} elapsed_ms={}",
            id_, operation_, address_, status, bytes, ElapsedMilliseconds(started_)));
    }

private:
    uint64_t id_;
    const char* operation_;
    std::string address_;
    BluetoothUUID characteristic_;
    std::chrono::steady_clock::time_point started_;
    bool finished_ = false;
    bool enabled_ = false;
};

}  // namespace

PeripheralWindows::PeripheralWindows(BluetoothLEDevice device) {
    device_ = device;
    identifier_ = winrt::to_string(device.Name());
    address_ = _mac_address_to_str(device.BluetoothAddress());
    address_type_ = BluetoothAddressType::PUBLIC;

    // NOTE: We're assuming that the device is connectable, as this constructor is only called
    // when the device has paired in the past.
    connectable_ = true;
}

PeripheralWindows::PeripheralWindows(advertising_data_t advertising_data) {
    address_type_ = advertising_data.address_type;
    identifier_ = advertising_data.identifier;
    address_ = advertising_data.mac_address;
    rssi_ = advertising_data.rssi;
    tx_power_ = advertising_data.tx_power;
    manufacturer_data_ = advertising_data.manufacturer_data;
    service_data_ = advertising_data.service_data;
    connectable_ = advertising_data.connectable;
}

PeripheralWindows::~PeripheralWindows() {
    try {
        ScopedCleanupDeadline cleanup_budget;
        MtaManager::get().execute_sync([this]() { _cleanup_connection("destructor"); });
    } catch (...) {}
}

void* PeripheralWindows::underlying() const {
    return reinterpret_cast<void*>(const_cast<BluetoothLEDevice*>(&device_));
}

OrbBle::BluetoothAddressType PeripheralWindows::address_type() { std::lock_guard<std::mutex> guard(advertising_mutex_); return address_type_; }

std::string PeripheralWindows::identifier() { std::lock_guard<std::mutex> guard(advertising_mutex_); return identifier_; }

BluetoothAddress PeripheralWindows::address() { return address_; }

int16_t PeripheralWindows::rssi() { std::lock_guard<std::mutex> guard(advertising_mutex_); return rssi_; }

int16_t PeripheralWindows::tx_power() { std::lock_guard<std::mutex> guard(advertising_mutex_); return tx_power_; }

uint16_t PeripheralWindows::mtu() {
    if (!is_connected()) return 0;

    // The value provided by the MaxPduSize includes an extra 3 bytes from the GATT header
    // which needs to be removed.
    return MtaManager::get().execute_sync<uint16_t>([this]() { return mtu_ > 3 ? mtu_ - 3 : 0; });
}

void PeripheralWindows::update_advertising_data(advertising_data_t advertising_data) {
    std::lock_guard<std::mutex> guard(advertising_mutex_);
    if (advertising_data.identifier != "") {
        identifier_ = advertising_data.identifier;
    }
    rssi_ = advertising_data.rssi;
    tx_power_ = advertising_data.tx_power;
    address_type_ = advertising_data.address_type;
    // Windows may deliver the scan response before the connectable advertisement.
    // Once any packet identifies the peripheral as connectable, retain that state.
    connectable_ = connectable_ || advertising_data.connectable;
    manufacturer_data_ = advertising_data.manufacturer_data;

    advertising_data.service_data.merge(service_data_);
    service_data_ = advertising_data.service_data;
}

bool PeripheralWindows::is_disconnect_pending() const noexcept {
    return OrbBle::Config::WinRT::use_deferred_disconnect &&
           connection_state_ == ConnectionState::Disconnecting;
}

bool PeripheralWindows::_attempt_is_current(const std::shared_ptr<async_connect_attempt_t>& attempt) const {
    return !attempt->completed && attempt->generation == connection_generation_ &&
           connection_state_ == ConnectionState::Connecting;
}

PeripheralWindows::async_connect_result_t PeripheralWindows::_connect_async_winrt(uint64_t& owned_generation) {
    auto attempt = std::make_shared<async_connect_attempt_t>();
    attempt->started_at = std::chrono::steady_clock::now();
    attempt->deadline = std::min(operation_deadline, attempt->started_at + 30s);
    auto completion = attempt->completion.get_future();
    MtaManager::get().execute_sync([this, attempt, &owned_generation]() {
        if (connection_state_ == ConnectionState::Connected || connection_state_ == ConnectionState::Connecting)
            throw Exception::OperationFailed("The Windows BLE connection is already in use.");
        if (!_cleanup_connection("before-connect"))
            throw Exception::OperationFailed("Windows BLE native resource recovery failed; reconnect deferred.");
        attempt->generation = ++connection_generation_;
        owned_generation = attempt->generation;
        active_connect_attempt_ = attempt;
        connection_state_ = ConnectionState::Connecting;
        _start_device_acquisition(attempt);
    });
    if (completion.wait_until(attempt->deadline) != std::future_status::ready) {
        _complete_connect_attempt(attempt, {true, false, false, false});
        ScopedCleanupDeadline cleanup_budget;
        MtaManager::get().execute_sync([this, attempt]() {
            if (attempt->generation == connection_generation_) _cleanup_connection("connect-timeout");
        });
    }
    return completion.get();
}

void PeripheralWindows::_start_device_acquisition(const std::shared_ptr<async_connect_attempt_t>& attempt) {
    if (!_attempt_is_current(attempt)) return;
    if (std::chrono::steady_clock::now() >= attempt->deadline) {
        _complete_connect_attempt(attempt, {true, false, false, false});
        return;
    }
    const auto weak = weak_from_this();
    ORBBLE_LOG_INFO(fmt::format(
        "Windows BLE connect diagnostics phase=from_bluetooth_address stage=begin address={} generation={} owner_valid={}",
        address_, attempt->generation, !weak.expired()));
    if (weak.expired()) {
        ORBBLE_LOG_WARN("Windows BLE device has no shared owner; verify a full rebuild of the Windows backend.");
        _complete_connect_attempt(attempt, {});
        return;
    }
    try {
        auto operation = BluetoothLEDevice::FromBluetoothAddressAsync(_str_to_mac_address(address_));
        attempt->operation = operation.as<winrt::Windows::Foundation::IAsyncInfo>();
        operation.Completed([weak, attempt](const auto& op, winrt::Windows::Foundation::AsyncStatus status) {
            const auto queued_at = std::chrono::steady_clock::now();
            MtaManager::get().submit_task([weak, attempt, op, status, queued_at]() {
                attempt->operation = nullptr;
                BluetoothLEDevice acquired{nullptr};
                try {
                    auto self = weak.lock();
                    ORBBLE_LOG_INFO(fmt::format(
                        "Windows BLE connect diagnostics phase=from_bluetooth_address stage=callback generation={} async_status={} owner_valid={} current={} completion_queue_ms={}",
                        attempt->generation, static_cast<int>(status), !!self, self && self->_attempt_is_current(attempt),
                        ElapsedMilliseconds(queued_at)));
                    if (status == winrt::Windows::Foundation::AsyncStatus::Completed) acquired = op.GetResults();
                    if (!self || !self->_attempt_is_current(attempt)) {
                        _complete_connect_attempt(attempt, {});
                        if (acquired) acquired.Close();
                        return;
                    }
                    self->device_ = acquired;
                    ORBBLE_LOG_INFO(fmt::format(
                        "Windows BLE connect diagnostics phase=from_bluetooth_address address={} generation={} result={} elapsed_ms={}",
                        self->address_, attempt->generation, acquired ? "ready" : "null", ElapsedMilliseconds(attempt->started_at)));
                    if (!acquired) self->_complete_connect_attempt(attempt, {});
                    else self->_start_gatt_discovery(attempt, BluetoothCacheMode::Cached, 1);
                } catch (const std::exception& ex) {
                    ORBBLE_LOG_WARN(fmt::format(
                        "Windows BLE connect diagnostics phase=from_bluetooth_address stage=exception generation={} message={}",
                        attempt->generation, ex.what()));
                    _complete_connect_attempt(attempt, {});
                } catch (...) {
                    _complete_connect_attempt(attempt, {});
                }
            });
        });
    } catch (const std::exception& ex) {
        ORBBLE_LOG_WARN(fmt::format(
            "Windows BLE connect diagnostics phase=from_bluetooth_address stage=exception address={} generation={} message={}",
            address_, attempt->generation, ex.what()));
        _complete_connect_attempt(attempt, {});
    } catch (...) {
        _complete_connect_attempt(attempt, {});
    }
}

void PeripheralWindows::_start_gatt_discovery(const std::shared_ptr<async_connect_attempt_t>& attempt,
                                              BluetoothCacheMode cache_mode, size_t attempt_number) {
    if (!_attempt_is_current(attempt)) return;
    if (std::chrono::steady_clock::now() >= attempt->deadline) {
        _complete_connect_attempt(attempt, {true, true, false, false});
        return;
    }
    const auto weak = weak_from_this();
    const auto started = std::chrono::steady_clock::now();
    ORBBLE_LOG_INFO(fmt::format(
        "Windows BLE connect diagnostics phase=gatt_discovery stage=begin address={} generation={} attempt={} cache_mode={} owner_valid={}",
        address_, attempt->generation, attempt_number, CacheModeName(cache_mode), !weak.expired()));
    if (weak.expired()) {
        _complete_connect_attempt(attempt, {false, true, false, false});
        return;
    }
    try {
        if (!_clear_gatt_map()) throw Exception::OperationFailed("Unable to close the old GATT cache.");
        auto operation = device_.GetGattServicesAsync(cache_mode);
        attempt->operation = operation.as<winrt::Windows::Foundation::IAsyncInfo>();
        operation.Completed([weak, attempt, cache_mode, attempt_number, started](const auto& op,
                             winrt::Windows::Foundation::AsyncStatus status) {
            MtaManager::get().submit_task([weak, attempt, cache_mode, attempt_number, started, op, status]() {
                attempt->operation = nullptr;
                GattDeviceServicesResult services{nullptr};
                try {
                    if (status == winrt::Windows::Foundation::AsyncStatus::Completed) services = op.GetResults();
                    auto self = weak.lock();
                    if (!self || !self->_attempt_is_current(attempt)) {
                        _complete_connect_attempt(attempt, {false, true, false, false});
                        if (services) for (auto service : services.Services()) {
                            try { service.Close(); } catch (...) {}
                        }
                        return;
                    }
                    const bool ready = services && self->_cache_gatt_services(services, cache_mode, attempt_number);
                    const bool connected = self->device_ &&
                        self->device_.ConnectionStatus() == BluetoothConnectionStatus::Connected;
                    ORBBLE_LOG_INFO(fmt::format(
                        "Windows BLE connect diagnostics phase=gatt_discovery address={} generation={} attempt={} cache_mode={} gatt_ready={} connected={} elapsed_ms={} total_ms={}",
                        self->address_, attempt->generation, attempt_number, CacheModeName(cache_mode), ready, connected,
                        ElapsedMilliseconds(started), ElapsedMilliseconds(attempt->started_at)));
                    if (ready || attempt_number >= 3) {
                        self->_complete_connect_attempt(attempt, {false, true, ready, connected});
                    } else {
                        MtaManager::get().submit_delayed_task([weak, attempt, attempt_number]() {
                            if (auto owner = weak.lock())
                                owner->_start_gatt_discovery(attempt, BluetoothCacheMode::Uncached, attempt_number + 1);
                            else _complete_connect_attempt(attempt, {false, true, false, false});
                        }, std::chrono::milliseconds(200 * attempt_number));
                    }
                } catch (const std::exception& ex) {
                    ORBBLE_LOG_WARN(fmt::format(
                        "Windows BLE connect diagnostics phase=gatt_discovery stage=exception generation={} attempt={} message={}",
                        attempt->generation, attempt_number, ex.what()));
                    _complete_connect_attempt(attempt, {false, true, false, false});
                } catch (...) {
                    _complete_connect_attempt(attempt, {false, true, false, false});
                }
            });
        });
    } catch (const std::exception& ex) {
        ORBBLE_LOG_WARN(fmt::format(
            "Windows BLE connect diagnostics phase=gatt_discovery stage=exception address={} generation={} attempt={} message={}",
            address_, attempt->generation, attempt_number, ex.what()));
        _complete_connect_attempt(attempt, {false, true, false, false});
    } catch (...) {
        _complete_connect_attempt(attempt, {false, true, false, false});
    }
}

void PeripheralWindows::_complete_connect_attempt(const std::shared_ptr<async_connect_attempt_t>& attempt,
                                                   async_connect_result_t result) {
    if (!attempt->completed.exchange(true)) attempt->completion.set_value(result);
}

bool PeripheralWindows::_cache_gatt_services(const GattDeviceServicesResult& services_result,
                                              BluetoothCacheMode cache_mode, size_t attempt_number) {
    if (services_result.Status() != GattCommunicationStatus::Success) {
        ORBBLE_LOG_WARN(fmt::format(
            "Windows BLE GetGattServicesAsync failed. attempt={} cache_mode={} status={}", attempt_number,
            CacheModeName(cache_mode), static_cast<int>(services_result.Status())));
        return false;
    }

    auto gatt_services = services_result.Services();
    ORBBLE_LOG_INFO(fmt::format("Windows BLE service discovery attempt={} cache_mode={} returned count={}",
                                   attempt_number, CacheModeName(cache_mode), gatt_services.Size()));
    if (gatt_services.Size() == 0) {
        ORBBLE_LOG_WARN("Windows BLE service discovery returned an empty GATT tree.");
        return false;
    }

    for (GattDeviceService&& service : gatt_services) {
        gatt_service_t gatt_service;
        gatt_service.obj = service;

        gatt_service.session = service.Session();
        if (gatt_service.session && gatt_service.session.CanMaintainConnection()) {
            gatt_service.session.MaintainConnection(true);
            mtu_ = gatt_service.session.MaxPduSize();
        }

        const std::string service_uuid = guid_to_uuid(service.Uuid());
        gatt_map_.emplace(service_uuid, std::move(gatt_service));
    }

    return true;
}

void PeripheralWindows::connect() {
    if (!BackendWinRT::get()->bluetooth_enabled()) throw Exception::OperationFailed("Bluetooth is not enabled.");
    uint64_t owned_generation = 0;
    try {
        const auto result = _connect_async_winrt(owned_generation);
        if (result.timed_out) throw OperationTimedOut();
        if (!result.device_acquired || !result.gatt_ready || !result.connected)
            throw Exception::OperationFailed("Failed to connect to device or discover its GATT services.");
        MtaManager::get().execute_sync([this]() {
            if (!device_ || connection_state_ != ConnectionState::Connecting) throw Exception::NotConnected();
            const auto weak = weak_from_this();
            const auto generation = connection_generation_;
            connection_status_changed_token_ = device_.ConnectionStatusChanged(
                [weak, generation](const BluetoothLEDevice& source, const auto&) {
                    MtaManager::get().submit_task([weak, generation, source]() {
                        if (auto self = weak.lock()) self->_handle_disconnect(generation, source);
                    });
                });
            if (device_.ConnectionStatus() != BluetoothConnectionStatus::Connected) throw Exception::NotConnected();
            connection_state_ = ConnectionState::Connected;
            active_connect_attempt_.reset();
            callback_on_disconnected_pending_ = true;
            ORBBLE_LOG_INFO(fmt::format("Windows BLE lifecycle address={} generation={} action=connected", address_, generation));
        });
    } catch (...) {
        ScopedCleanupDeadline cleanup_budget;
        MtaManager::get().execute_sync([this, owned_generation]() {
            if (owned_generation != 0 && owned_generation == connection_generation_) _cleanup_connection("connect-failed");
        });
        throw;
    }
    SAFE_CALLBACK_CALL(callback_on_connected_);
}

void PeripheralWindows::_handle_disconnect(uint64_t generation, const BluetoothLEDevice& source) {
    if (generation != connection_generation_ || !device_ || source != device_) {
        ORBBLE_LOG_INFO(fmt::format("Windows BLE lifecycle address={} callback_generation={} generation={} action=ignore-old-callback",
                                      address_, generation, connection_generation_));
        return;
    }
    try {
        if (source.ConnectionStatus() != BluetoothConnectionStatus::Disconnected) return;
    } catch (...) { return; }
    const bool notify = callback_on_disconnected_pending_.exchange(false);
    _cleanup_connection("remote-disconnect");
    if (notify) SAFE_CALLBACK_CALL(callback_on_disconnected_);
}

bool PeripheralWindows::_cleanup_connection(const char* reason) noexcept {
    const auto started = std::chrono::steady_clock::now();
    const auto previous = connection_state_.load();
    const bool had_native_resources = device_ || connection_status_changed_token_ || active_connect_attempt_ ||
                                      !gatt_map_.empty() || !cancelled_operations_.empty();
    const auto generation = connection_generation_++;
    connection_state_ = ConnectionState::Disconnecting;
    bool released = true;
    try {
        if (active_connect_attempt_) {
            auto attempt = std::move(active_connect_attempt_);
            _complete_connect_attempt(attempt, {});
            if (attempt->operation) {
                try { attempt->operation.Cancel(); } catch (...) {}
                cancelled_operations_.push_back(attempt->operation);
                attempt->operation = nullptr;
            }
        }
        if (device_ && connection_status_changed_token_) {
            try {
                device_.ConnectionStatusChanged(connection_status_changed_token_);
                connection_status_changed_token_ = {};
            } catch (...) { released = false; }
        }
        for (auto it = cancelled_operations_.begin(); it != cancelled_operations_.end();) {
            if (it->Status() == winrt::Windows::Foundation::AsyncStatus::Started) {
                try { it->Cancel(); } catch (...) {}
                ++it;
                released = false;
            } else {
                it = cancelled_operations_.erase(it);
            }
        }
        if (cancelled_operations_.empty()) {
            released = _clear_gatt_map() && released;
            if (device_) {
                try {
                    device_.Close();
                    if (!connection_status_changed_token_) device_ = nullptr;
                } catch (...) { released = false; }
            }
        }
    } catch (...) { released = false; }
    mtu_ = 0;
    connection_state_ = released ? ConnectionState::Disconnected : ConnectionState::RecoveryFailed;
    try {
        // Scanned peripherals commonly reach destruction without ever owning
        // a connection. Keep cleanup diagnostics for actual state or resources.
        if (previous != ConnectionState::Disconnected || had_native_resources || !released) {
            ORBBLE_LOG_INFO(fmt::format(
                "Windows BLE lifecycle address={} generation={} old_state={} new_state={} action=cleanup reason={} native_released={} elapsed_ms={}",
                address_, generation, static_cast<int>(previous), static_cast<int>(connection_state_.load()), reason,
                released, ElapsedMilliseconds(started)));
        }
    } catch (...) {}
    return released;
}

void PeripheralWindows::disconnect() {
    ScopedCleanupDeadline cleanup_budget;
    const bool released = MtaManager::get().execute_sync<bool>([this]() {
        return _cleanup_connection("explicit-disconnect");
    });
    if (callback_on_disconnected_pending_.exchange(false)) SAFE_CALLBACK_CALL(callback_on_disconnected_);
    if (!released) throw Exception::OperationFailed("Windows BLE native resource release is still pending or failed.");
}

bool PeripheralWindows::is_connected() {
    return MtaManager::get().execute_sync<bool>([this]() {
        return connection_state_ == ConnectionState::Connected && device_ &&
               device_.ConnectionStatus() == BluetoothConnectionStatus::Connected;
    });
}

bool PeripheralWindows::is_connectable() { std::lock_guard<std::mutex> guard(advertising_mutex_); return connectable_; }

bool PeripheralWindows::is_paired() {
    const BluetoothAddress target_address = address_;
    const winrt::hstring aqs_filter = BluetoothLEDevice::GetDeviceSelectorFromPairingState(true);

    return MtaManager::get().execute_sync<bool>([target_address, aqs_filter]() {
        auto dev_info_collection = async_get(Devices::Enumeration::DeviceInformation::FindAllAsync(aqs_filter));

        for (const auto& dev_info : dev_info_collection) {
            if (_bluetooth_address_from_id(winrt::to_string(dev_info.Id())) == target_address) {
                return true;
            }
        }

        return false;
    });
}

void PeripheralWindows::unpair() { throw Exception::OperationNotSupported(); }

SharedPtrVector<ServiceBase> PeripheralWindows::available_services() {
    return MtaManager::get().execute_sync<SharedPtrVector<ServiceBase>>([this]() {
    ScopedCancelledOperationSink cancelled([this](auto op) { cancelled_operations_.push_back(op); });
    SharedPtrVector<ServiceBase> service_list;
    for (auto& [service_uuid, service] : gatt_map_) {
        if (!service.characteristics_loaded) {
            (void)_ensure_characteristics_cached(service_uuid, BluetoothCacheMode::Cached);
        }

        auto service_it = gatt_map_.find(service_uuid);
        if (service_it == gatt_map_.end()) {
            continue;
        }

        if (service_it->second.characteristics.empty()) {
            (void)_ensure_characteristics_cached(service_uuid, BluetoothCacheMode::Uncached);
        }

        service_it = gatt_map_.find(service_uuid);
        if (service_it == gatt_map_.end()) {
            continue;
        }

        // Build the list of characteristics for the service.
        SharedPtrVector<CharacteristicBase> characteristic_list;
        for (auto& [characteristic_uuid, characteristic] : service_it->second.characteristics) {
            // Descriptor discovery is intentionally lazy to keep the connection path fast.
            SharedPtrVector<DescriptorBase> descriptor_list;
            for (auto& [descriptor_uuid, descriptor] : characteristic.descriptors) {
                descriptor_list.push_back(std::make_shared<DescriptorBase>(descriptor_uuid));
            }

            uint32_t properties = MtaManager::get().execute_sync<uint32_t>([&characteristic]() {
                return (uint32_t)characteristic.obj.CharacteristicProperties();
            });

            bool can_read = (properties & (uint32_t)GattCharacteristicProperties::Read) != 0;
            bool can_write_request = (properties & (uint32_t)GattCharacteristicProperties::Write) != 0;
            bool can_write_command = (properties & (uint32_t)GattCharacteristicProperties::WriteWithoutResponse) != 0;
            bool can_notify = (properties & (uint32_t)GattCharacteristicProperties::Notify) != 0;
            bool can_indicate = (properties & (uint32_t)GattCharacteristicProperties::Indicate) != 0;

            characteristic_list.push_back(
                std::make_shared<CharacteristicBase>(characteristic_uuid, descriptor_list, can_read, can_write_request,
                                                     can_write_command, can_notify, can_indicate));
        }
        service_list.push_back(std::make_shared<ServiceBase>(service_uuid, characteristic_list));
    }

    return service_list;
    });
}

SharedPtrVector<ServiceBase> PeripheralWindows::advertised_services() {
    std::lock_guard<std::mutex> guard(advertising_mutex_);
    SharedPtrVector<ServiceBase> service_list;
    for (auto& [service_uuid, data] : service_data_) {
        service_list.push_back(std::make_shared<ServiceBase>(service_uuid, data));
    }

    return service_list;
}

std::map<uint16_t, ByteArray> PeripheralWindows::manufacturer_data() {
    std::lock_guard<std::mutex> guard(advertising_mutex_);
    return manufacturer_data_;
}

ByteArray PeripheralWindows::read(BluetoothUUID const& service, BluetoothUUID const& characteristic) {
    const auto queued_at = std::chrono::steady_clock::now();
    const std::string device_address = address();

    return MtaManager::get().execute_sync<ByteArray>([this, service, queued_at, device_address, characteristic]() {
        ScopedCancelledOperationSink cancelled([this](auto op) { cancelled_operations_.push_back(op); });
        const auto gatt_characteristic = _fetch_characteristic(service, characteristic).obj;
        GattIoTrace trace("read", device_address, characteristic, queued_at);
        // Validate that the operation can be performed.
        uint32_t gatt_characteristic_prop = (uint32_t)gatt_characteristic.CharacteristicProperties();
        if ((gatt_characteristic_prop & (uint32_t)GattCharacteristicProperties::Read) == 0) {
            throw OrbBle::Exception::OperationNotSupported("read", guid_to_uuid(gatt_characteristic.Uuid()));
        }

        // Read the value.
        auto result = async_get(gatt_characteristic.ReadValueAsync(Devices::Bluetooth::BluetoothCacheMode::Uncached));
        const size_t response_size = result.Status() == GenericAttributeProfile::GattCommunicationStatus::Success &&
                                             result.Value() ? result.Value().Length() : 0;
        trace.Finish(static_cast<int>(result.Status()), response_size);
        if (result.Status() != GenericAttributeProfile::GattCommunicationStatus::Success) {
            throw OrbBle::Exception::OperationFailed();
        }
        return ibuffer_to_bytearray(result.Value());
    });
}

void PeripheralWindows::write_request(BluetoothUUID const& service, BluetoothUUID const& characteristic,
                                     ByteArray const& data) {
    const auto queued_at = std::chrono::steady_clock::now();
    const std::string device_address = address();
    const std::string prefix = data.size() >= 4 ? std::string(reinterpret_cast<const char*>(data.data()), 4) : "";
    const std::string command = prefix == "A001" || prefix == "A002" ? prefix : "other";

    MtaManager::get().execute_sync([this, service, &data, queued_at, device_address, characteristic, command]() {
        ScopedCancelledOperationSink cancelled([this](auto op) { cancelled_operations_.push_back(op); });
        const auto gatt_characteristic = _fetch_characteristic(service, characteristic).obj;
        GattIoTrace trace("write_request", device_address, characteristic, queued_at, command);
        // Validate that the operation can be performed.
        uint32_t gatt_characteristic_prop = (uint32_t)gatt_characteristic.CharacteristicProperties();
        if ((gatt_characteristic_prop & (uint32_t)GattCharacteristicProperties::Write) == 0) {
            throw OrbBle::Exception::OperationNotSupported("write_request", guid_to_uuid(gatt_characteristic.Uuid()));
        }

        // Convert the request data to a buffer.
        winrt::Windows::Storage::Streams::IBuffer buffer = bytearray_to_ibuffer(data);

        // Write the value.
        auto result = async_get(gatt_characteristic.WriteValueAsync(buffer, GattWriteOption::WriteWithResponse));
        trace.Finish(static_cast<int>(result), data.size());
        if (result != GenericAttributeProfile::GattCommunicationStatus::Success) {
            throw OrbBle::Exception::OperationFailed();
        }
    });
}

void PeripheralWindows::write_command(BluetoothUUID const& service, BluetoothUUID const& characteristic,
                                      ByteArray const& data) {

    MtaManager::get().execute_sync([this, service, characteristic, &data]() {
        ScopedCancelledOperationSink cancelled([this](auto op) { cancelled_operations_.push_back(op); });
        const auto gatt_characteristic = _fetch_characteristic(service, characteristic).obj;
        // Validate that the operation can be performed.
        uint32_t gatt_characteristic_prop = (uint32_t)gatt_characteristic.CharacteristicProperties();
        if ((gatt_characteristic_prop & (uint32_t)GattCharacteristicProperties::WriteWithoutResponse) == 0) {
            throw OrbBle::Exception::OperationNotSupported("write_command", guid_to_uuid(gatt_characteristic.Uuid()));
        }

        // Convert the request data to a buffer.
        winrt::Windows::Storage::Streams::IBuffer buffer = bytearray_to_ibuffer(data);

        // Write the value.
        auto result = async_get(gatt_characteristic.WriteValueAsync(buffer, GattWriteOption::WriteWithoutResponse));
        if (result != GenericAttributeProfile::GattCommunicationStatus::Success) {
            throw OrbBle::Exception::OperationFailed();
        }
    });
}

void PeripheralWindows::notify(BluetoothUUID const& service, BluetoothUUID const& characteristic,
                               std::function<void(ByteArray payload)> callback) {
    _subscribe(service, characteristic, std::move(callback), GattCharacteristicProperties::Notify,
               GattClientCharacteristicConfigurationDescriptorValue::Notify);
}

void PeripheralWindows::indicate(BluetoothUUID const& service, BluetoothUUID const& characteristic,
                                 std::function<void(ByteArray payload)> callback) {
    _subscribe(service, characteristic, std::move(callback), GattCharacteristicProperties::Indicate,
               GattClientCharacteristicConfigurationDescriptorValue::Indicate);
}

void PeripheralWindows::unsubscribe(BluetoothUUID const& service, BluetoothUUID const& characteristic) {

    MtaManager::get().execute_sync([this, service, characteristic]() {
        ScopedCancelledOperationSink cancelled([this](auto op) { cancelled_operations_.push_back(op); });
        auto& gatt_characteristic_holder = _fetch_characteristic(service, characteristic);
        const auto gatt_characteristic = gatt_characteristic_holder.obj;
        if (gatt_characteristic_holder.value_changed_token) {
            // Unregister the callback.
            gatt_characteristic.ValueChanged(gatt_characteristic_holder.value_changed_token);
            gatt_characteristic_holder.value_changed_token = {0};
        }

        // Start the indication.
        auto result = async_get(gatt_characteristic.WriteClientCharacteristicConfigurationDescriptorWithResultAsync(
            GattClientCharacteristicConfigurationDescriptorValue::None));

        if (result.Status() != GenericAttributeProfile::GattCommunicationStatus::Success) {
            throw OrbBle::Exception::OperationFailed();
        }
    });
}

ByteArray PeripheralWindows::read(BluetoothUUID const& service, BluetoothUUID const& characteristic,
                                  BluetoothUUID const& descriptor) {

    return MtaManager::get().execute_sync<ByteArray>([this, service, characteristic, descriptor]() {
        ScopedCancelledOperationSink cancelled([this](auto op) { cancelled_operations_.push_back(op); });
        const auto gatt_descriptor = _fetch_descriptor(service, characteristic, descriptor);
        // Read the value.
        auto result = async_get(gatt_descriptor.ReadValueAsync(Devices::Bluetooth::BluetoothCacheMode::Uncached));
        if (result.Status() != GenericAttributeProfile::GattCommunicationStatus::Success) {
            throw OrbBle::Exception::OperationFailed();
        }
        return ibuffer_to_bytearray(result.Value());
    });
}

void PeripheralWindows::write(BluetoothUUID const& service, BluetoothUUID const& characteristic,
                              BluetoothUUID const& descriptor, ByteArray const& data) {

    MtaManager::get().execute_sync([this, service, characteristic, descriptor, &data]() {
        ScopedCancelledOperationSink cancelled([this](auto op) { cancelled_operations_.push_back(op); });
        const auto gatt_descriptor = _fetch_descriptor(service, characteristic, descriptor);
        // Convert the request data to a buffer.
        winrt::Windows::Storage::Streams::IBuffer buffer = bytearray_to_ibuffer(data);

        // Write the value.
        auto result = async_get(gatt_descriptor.WriteValueWithResultAsync(buffer));
        if (result.Status() != GenericAttributeProfile::GattCommunicationStatus::Success) {
            throw OrbBle::Exception::OperationFailed();
        }
    });
}

void PeripheralWindows::set_callback_on_connected(std::function<void()> on_connected) {
    if (on_connected) {
        callback_on_connected_.load(std::move(on_connected));
    } else {
        callback_on_connected_.unload();
    }
}

void PeripheralWindows::set_callback_on_disconnected(std::function<void()> on_disconnected) {
    if (on_disconnected) {
        callback_on_disconnected_.load(std::move(on_disconnected));
    } else {
        callback_on_disconnected_.unload();
    }
}

// Private methods

void PeripheralWindows::_subscribe(BluetoothUUID const& service, BluetoothUUID const& characteristic,
                                   std::function<void(ByteArray payload)> callback,
                                   GattCharacteristicProperties property,
                                   GattClientCharacteristicConfigurationDescriptorValue descriptor_value) {

    MtaManager::get().execute_sync([this, service, characteristic, callback, property, descriptor_value]() {
        ScopedCancelledOperationSink cancelled([this](auto op) { cancelled_operations_.push_back(op); });
        auto& gatt_characteristic_holder = _fetch_characteristic(service, characteristic);
        const auto gatt_characteristic = gatt_characteristic_holder.obj;
        // Validate that the operation can be performed.
        uint32_t gatt_characteristic_prop = (uint32_t)gatt_characteristic.CharacteristicProperties();
        if ((gatt_characteristic_prop & (uint32_t)property) == 0) {
            std::string operation = (property == GattCharacteristicProperties::Notify) ? "notify" : "indicate";
            throw OrbBle::Exception::OperationNotSupported(operation, guid_to_uuid(gatt_characteristic.Uuid()));
        }

        // If a notification for the given characteristic is already in progress, swap the callbacks.
        if (gatt_characteristic_holder.value_changed_token) {
            ORBBLE_LOG_WARN("A notification for the given characteristic is already in progress. Swapping callbacks.");
            // Unregister the callback.
            gatt_characteristic.ValueChanged(gatt_characteristic_holder.value_changed_token);
            gatt_characteristic_holder.value_changed_token = {0};
        }

        const auto weak = weak_from_this();
        const auto generation = connection_generation_;
        gatt_characteristic_holder.value_changed_callback = [weak, generation, callback](const GattCharacteristic&,
                                                                 const GattValueChangedEventArgs& args) {
            const auto payload = ibuffer_to_bytearray(args.CharacteristicValue());
            MtaManager::get().submit_task([weak, generation, callback, payload]() {
                if (auto self = weak.lock()) {
                    if (generation == self->connection_generation_ &&
                        self->connection_state_ == ConnectionState::Connected) SAFE_CALLBACK_CALL(callback, payload);
                }
            });
        };

        // Register the callback.
        gatt_characteristic_holder.value_changed_token = gatt_characteristic.ValueChanged(
            gatt_characteristic_holder.value_changed_callback);

        // Start the notification.
        auto result = async_get(
            gatt_characteristic.WriteClientCharacteristicConfigurationDescriptorWithResultAsync(descriptor_value));

        if (result.Status() != GenericAttributeProfile::GattCommunicationStatus::Success) {
            throw OrbBle::Exception::OperationFailed();
        }
    });
}

bool PeripheralWindows::_clear_gatt_map() noexcept {
    bool released = true;
    for (auto it = gatt_map_.begin(); it != gatt_map_.end();) {
        auto& service = it->second;
        bool closed = true;
        for (auto& entry : service.characteristics) {
            auto& characteristic = entry.second;
            if (characteristic.obj && characteristic.value_changed_token) {
                try {
                    characteristic.obj.ValueChanged(characteristic.value_changed_token);
                    characteristic.value_changed_token = {};
                    characteristic.value_changed_callback = {};
                } catch (...) { closed = false; }
            }
        }
        try {
            if (service.session) {
                if (service.session.CanMaintainConnection()) service.session.MaintainConnection(false);
                service.session.Close();
                service.session = nullptr;
            }
        } catch (...) { closed = false; }
        try { if (service.obj) service.obj.Close(); } catch (...) { closed = false; }
        if (closed) it = gatt_map_.erase(it);
        else { released = false; ++it; }
    }
    return released;
}

bool PeripheralWindows::_ensure_service_cached(const BluetoothUUID& service_uuid, BluetoothCacheMode cache_mode) {
    if (gatt_map_.find(service_uuid) != gatt_map_.end()) {
        return true;
    }

    return MtaManager::get().execute_sync<bool>([this, service_uuid, cache_mode]() {
        auto services_result = async_get(device_.GetGattServicesAsync(cache_mode));
        if (services_result.Status() != GattCommunicationStatus::Success) {
            ORBBLE_LOG_WARN(fmt::format("Windows BLE lazy GetGattServicesAsync failed. cache_mode={} status={}",
                                           CacheModeName(cache_mode), static_cast<int>(services_result.Status())));
            return false;
        }

        auto gatt_services = services_result.Services();
        ORBBLE_LOG_INFO(fmt::format("Windows BLE lazy service discovery cache_mode={} returned count={}",
                                       CacheModeName(cache_mode), gatt_services.Size()));
        for (GattDeviceService&& service : gatt_services) {
            std::string discovered_service_uuid = guid_to_uuid(service.Uuid());
            if (gatt_map_.find(discovered_service_uuid) != gatt_map_.end()) {
                continue;
            }

            gatt_service_t gatt_service;
            gatt_service.obj = service;
            gatt_service.session = service.Session();
            if (gatt_service.session && gatt_service.session.CanMaintainConnection()) {
                gatt_service.session.MaintainConnection(true);
                mtu_ = gatt_service.session.MaxPduSize();
            }
            gatt_map_.emplace(discovered_service_uuid, std::move(gatt_service));
        }

        return gatt_map_.find(service_uuid) != gatt_map_.end();
    });
}

bool PeripheralWindows::_ensure_characteristics_cached(const BluetoothUUID& service_uuid, BluetoothCacheMode cache_mode) {
    auto service_it = gatt_map_.find(service_uuid);
    if (service_it == gatt_map_.end()) {
        return false;
    }

    return MtaManager::get().execute_sync<bool>([this, service_uuid, cache_mode]() {
        auto current_service_it = gatt_map_.find(service_uuid);
        if (current_service_it == gatt_map_.end()) {
            return false;
        }

        auto& service = current_service_it->second;
        auto characteristics_result = async_get(service.obj.GetCharacteristicsAsync(cache_mode));
        if (characteristics_result.Status() != GattCommunicationStatus::Success) {
            ORBBLE_LOG_WARN(fmt::format(
                "Windows BLE lazy GetCharacteristicsAsync failed. service={} cache_mode={} status={}",
                service_uuid, CacheModeName(cache_mode), static_cast<int>(characteristics_result.Status())));
            return false;
        }

        auto gatt_characteristics = characteristics_result.Characteristics();
        ORBBLE_LOG_INFO(fmt::format(
            "Windows BLE lazy characteristic discovery service={} cache_mode={} returned count={}", service_uuid,
            CacheModeName(cache_mode), gatt_characteristics.Size()));
        for (GattCharacteristic&& characteristic : gatt_characteristics) {
            std::string characteristic_uuid = guid_to_uuid(characteristic.Uuid());
            auto characteristic_it = service.characteristics.find(characteristic_uuid);
            if (characteristic_it == service.characteristics.end()) {
                gatt_characteristic_t gatt_characteristic;
                gatt_characteristic.obj = characteristic;
                service.characteristics.emplace(characteristic_uuid, std::move(gatt_characteristic));
            } else if (characteristic_it->second.obj == nullptr) {
                characteristic_it->second.obj = characteristic;
            }
        }

        service.characteristics_loaded = true;
        return true;
    });
}

bool PeripheralWindows::_ensure_descriptors_cached(const BluetoothUUID& service_uuid,
                                                   const BluetoothUUID& characteristic_uuid,
                                                   BluetoothCacheMode cache_mode) {
    auto service_it = gatt_map_.find(service_uuid);
    if (service_it == gatt_map_.end()) {
        return false;
    }

    auto characteristic_it = service_it->second.characteristics.find(characteristic_uuid);
    if (characteristic_it == service_it->second.characteristics.end()) {
        return false;
    }

    return MtaManager::get().execute_sync<bool>([this, service_uuid, characteristic_uuid, cache_mode]() {
        auto current_service_it = gatt_map_.find(service_uuid);
        if (current_service_it == gatt_map_.end()) {
            return false;
        }

        auto current_characteristic_it = current_service_it->second.characteristics.find(characteristic_uuid);
        if (current_characteristic_it == current_service_it->second.characteristics.end()) {
            return false;
        }

        auto& characteristic = current_characteristic_it->second;
        auto descriptors_result = async_get(characteristic.obj.GetDescriptorsAsync(cache_mode));
        if (descriptors_result.Status() != GattCommunicationStatus::Success) {
            ORBBLE_LOG_WARN(fmt::format(
                "Windows BLE lazy GetDescriptorsAsync failed. service={} characteristic={} cache_mode={} status={}",
                service_uuid, characteristic_uuid, CacheModeName(cache_mode),
                static_cast<int>(descriptors_result.Status())));
            return false;
        }

        auto gatt_descriptors = descriptors_result.Descriptors();
        ORBBLE_LOG_INFO(fmt::format(
            "Windows BLE lazy descriptor discovery service={} characteristic={} cache_mode={} returned count={}",
            service_uuid, characteristic_uuid, CacheModeName(cache_mode), gatt_descriptors.Size()));
        for (GattDescriptor&& descriptor : gatt_descriptors) {
            std::string descriptor_uuid = guid_to_uuid(descriptor.Uuid());
            auto descriptor_it = characteristic.descriptors.find(descriptor_uuid);
            if (descriptor_it == characteristic.descriptors.end()) {
                gatt_descriptor_t gatt_descriptor;
                gatt_descriptor.obj = descriptor;
                characteristic.descriptors.emplace(descriptor_uuid, std::move(gatt_descriptor));
            } else if (descriptor_it->second.obj == nullptr) {
                descriptor_it->second.obj = descriptor;
            }
        }

        characteristic.descriptors_loaded = true;
        return true;
    });
}

gatt_service_t& PeripheralWindows::_fetch_service(const BluetoothUUID& service_uuid) {
    if (!device_ || connection_state_ != ConnectionState::Connected) throw Exception::NotConnected();
    auto service_it = gatt_map_.find(service_uuid);
    if (service_it != gatt_map_.end()) {
        return service_it->second;
    }

    if (!_ensure_service_cached(service_uuid, BluetoothCacheMode::Cached)) {
        (void)_ensure_service_cached(service_uuid, BluetoothCacheMode::Uncached);
    }

    service_it = gatt_map_.find(service_uuid);
    if (service_it == gatt_map_.end()) {
        throw OrbBle::Exception::ServiceNotFound(service_uuid);
    }

    return service_it->second;
}

gatt_characteristic_t& PeripheralWindows::_fetch_characteristic(const BluetoothUUID& service_uuid,
                                                                const BluetoothUUID& characteristic_uuid) {
    gatt_service_t& service = _fetch_service(service_uuid);

    auto characteristic_it = service.characteristics.find(characteristic_uuid);
    if (characteristic_it != service.characteristics.end()) {
        return characteristic_it->second;
    }

    if (!service.characteristics_loaded) {
        (void)_ensure_characteristics_cached(service_uuid, BluetoothCacheMode::Cached);
        characteristic_it = service.characteristics.find(characteristic_uuid);
        if (characteristic_it != service.characteristics.end()) {
            return characteristic_it->second;
        }
    }

    (void)_ensure_characteristics_cached(service_uuid, BluetoothCacheMode::Uncached);
    characteristic_it = service.characteristics.find(characteristic_uuid);
    if (characteristic_it == service.characteristics.end()) {
        throw OrbBle::Exception::CharacteristicNotFound(characteristic_uuid);
    }

    return characteristic_it->second;
}

GattDescriptor PeripheralWindows::_fetch_descriptor(const BluetoothUUID& service_uuid,
                                                    const BluetoothUUID& characteristic_uuid,
                                                    const BluetoothUUID& descriptor_uuid) {
    gatt_characteristic_t& characteristic = _fetch_characteristic(service_uuid, characteristic_uuid);

    auto descriptor_it = characteristic.descriptors.find(descriptor_uuid);
    if (descriptor_it != characteristic.descriptors.end()) {
        return descriptor_it->second.obj;
    }

    if (!characteristic.descriptors_loaded) {
        (void)_ensure_descriptors_cached(service_uuid, characteristic_uuid, BluetoothCacheMode::Cached);
        descriptor_it = characteristic.descriptors.find(descriptor_uuid);
        if (descriptor_it != characteristic.descriptors.end()) {
            return descriptor_it->second.obj;
        }
    }

    (void)_ensure_descriptors_cached(service_uuid, characteristic_uuid, BluetoothCacheMode::Uncached);
    descriptor_it = characteristic.descriptors.find(descriptor_uuid);
    if (descriptor_it == characteristic.descriptors.end()) {
        throw OrbBle::Exception::DescriptorNotFound(descriptor_uuid);
    }

    return descriptor_it->second.obj;
}

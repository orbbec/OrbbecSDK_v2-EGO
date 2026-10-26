#pragma once

#include <orbble/Exceptions.h>
#include <orbble/Service.h>
#include <orbble/Types.h>

#include "AdapterBaseTypes.h"
#include "PeripheralBase.h"

#include <kvn_safe_callback.hpp>

#include "winrt/Windows.Devices.Bluetooth.GenericAttributeProfile.h"
#include "winrt/Windows.Devices.Bluetooth.h"

#include <condition_variable>
#include <chrono>
#include <functional>
#include <atomic>
#include <future>
#include <map>
#include <memory>

using namespace winrt::Windows::Devices::Bluetooth;
using namespace winrt::Windows::Devices::Bluetooth::GenericAttributeProfile;

namespace OrbBle {

struct gatt_descriptor_t {
    GattDescriptor obj = nullptr;
};

struct gatt_characteristic_t {
    GattCharacteristic obj = nullptr;
    winrt::event_token value_changed_token{};
    std::function<void(const GattCharacteristic& sender, const GattValueChangedEventArgs& args)> value_changed_callback;
    std::map<BluetoothUUID, gatt_descriptor_t> descriptors;
    bool descriptors_loaded = false;
};

struct gatt_service_t {
    GattDeviceService obj = nullptr;
    GattSession session = nullptr;
    std::map<BluetoothUUID, gatt_characteristic_t> characteristics;
    bool characteristics_loaded = false;
};

class PeripheralWindows : public PeripheralBase, public std::enable_shared_from_this<PeripheralWindows> {
  public:
    PeripheralWindows(BluetoothLEDevice device);
    PeripheralWindows(advertising_data_t advertising_data);
    virtual ~PeripheralWindows();

    virtual void* underlying() const override;

    virtual std::string identifier() override;
    virtual BluetoothAddress address() override;
    virtual OrbBle::BluetoothAddressType address_type() override;
    virtual int16_t rssi() override;
    virtual int16_t tx_power() override;
    virtual uint16_t mtu() override;

    virtual void connect() override;
    virtual void disconnect() override;
    virtual bool is_connected() override;
    virtual bool is_connectable() override;
    virtual bool is_paired() override;
    virtual void unpair() override;

    virtual std::vector<std::shared_ptr<ServiceBase>> available_services() override;
    virtual std::vector<std::shared_ptr<ServiceBase>> advertised_services() override;
    virtual std::map<uint16_t, ByteArray> manufacturer_data() override;

    // clang-format off
    virtual ByteArray read(BluetoothUUID const& service, BluetoothUUID const& characteristic) override;
    virtual void write_request(BluetoothUUID const& service, BluetoothUUID const& characteristic, ByteArray const& data) override;
    virtual void write_command(BluetoothUUID const& service, BluetoothUUID const& characteristic, ByteArray const& data) override;
    virtual void notify(BluetoothUUID const& service, BluetoothUUID const& characteristic, std::function<void(ByteArray payload)> callback) override;
    virtual void indicate(BluetoothUUID const& service, BluetoothUUID const& characteristic, std::function<void(ByteArray payload)> callback) override;
    virtual void unsubscribe(BluetoothUUID const& service, BluetoothUUID const& characteristic) override;

    virtual ByteArray read(BluetoothUUID const& service, BluetoothUUID const& characteristic, BluetoothUUID const& descriptor) override;
    virtual void write(BluetoothUUID const& service, BluetoothUUID const& characteristic, BluetoothUUID const& descriptor, ByteArray const& data) override;
    // clang-format on

    virtual void set_callback_on_connected(std::function<void()> on_connected) override;
    virtual void set_callback_on_disconnected(std::function<void()> on_disconnected) override;

    // Internal methods not exposed to the user.

    void update_advertising_data(advertising_data_t advertising_data);
    bool is_disconnect_pending() const noexcept;

  private:
    BluetoothLEDevice device_{nullptr};

    // NOTE: Calling device_.Name() or device_.BluetoothAddress() might
    // cause a crash on some devices.
    // This is because any operation on the object before it is connected will
    // initiate a connection, which can then cause further cascading failures.
    // See:
    // https://docs.microsoft.com/en-us/uwp/api/windows.devices.bluetooth.bluetoothledevice.frombluetoothaddressasync

    std::string identifier_;
    BluetoothAddress address_;
    OrbBle::BluetoothAddressType address_type_;
    int16_t rssi_ = INT16_MIN;
    int16_t tx_power_ = INT16_MIN;
    uint16_t mtu_ = 0;
    bool connectable_;
    winrt::event_token connection_status_changed_token_{};
    std::mutex advertising_mutex_;
    // Native handles, cache, tokens and generations are accessed only on the MTA executor.
    uint64_t connection_generation_ = 0;

    // Tracks local resource ownership, not physical disconnect acknowledgement.
    enum class ConnectionState { Disconnected, Connecting, Connected, Disconnecting, RecoveryFailed };
    std::atomic<ConnectionState> connection_state_{ConnectionState::Disconnected};


    std::map<BluetoothUUID, gatt_service_t> gatt_map_;

    kvn::safe_callback<void()> callback_on_connected_;
    kvn::safe_callback<void()> callback_on_disconnected_;
    std::atomic_bool callback_on_disconnected_pending_{false};

    std::map<uint16_t, OrbBle::ByteArray> manufacturer_data_;
    std::map<BluetoothUUID, OrbBle::ByteArray> service_data_;

    struct async_connect_result_t {
        bool timed_out = false;
        bool device_acquired = false;
        bool gatt_ready = false;
        bool connected = false;
    };

    struct async_connect_attempt_t {
        std::promise<async_connect_result_t> completion;
        std::atomic_bool completed{false};
        std::chrono::steady_clock::time_point started_at;
        std::chrono::steady_clock::time_point deadline;
        uint64_t generation = 0;
        winrt::Windows::Foundation::IAsyncInfo operation{nullptr};
    };

    std::shared_ptr<async_connect_attempt_t> active_connect_attempt_;
    std::vector<winrt::Windows::Foundation::IAsyncInfo> cancelled_operations_;

    bool _attempt_is_current(const std::shared_ptr<async_connect_attempt_t>& attempt) const;
    bool _cleanup_connection(const char* reason) noexcept;
    void _handle_disconnect(uint64_t generation, const BluetoothLEDevice& source);
    async_connect_result_t _connect_async_winrt(uint64_t& owned_generation);
    void _start_device_acquisition(const std::shared_ptr<async_connect_attempt_t>& attempt);
    void _start_gatt_discovery(const std::shared_ptr<async_connect_attempt_t>& attempt,
                               BluetoothCacheMode cache_mode, size_t attempt_number);
    static void _complete_connect_attempt(const std::shared_ptr<async_connect_attempt_t>& attempt,
                                          async_connect_result_t result);
    bool _cache_gatt_services(const GattDeviceServicesResult& services_result, BluetoothCacheMode cache_mode,
                              size_t attempt_number);

    bool _clear_gatt_map() noexcept;
    friend struct PeripheralWindowsChecks;
    bool _ensure_service_cached(const BluetoothUUID& service_uuid, BluetoothCacheMode cache_mode);
    bool _ensure_characteristics_cached(const BluetoothUUID& service_uuid, BluetoothCacheMode cache_mode);
    bool _ensure_descriptors_cached(const BluetoothUUID& service_uuid, const BluetoothUUID& characteristic_uuid,
                                    BluetoothCacheMode cache_mode);

    gatt_service_t& _fetch_service(const BluetoothUUID& service_uuid);

    gatt_characteristic_t& _fetch_characteristic(const BluetoothUUID& service_uuid,
                                                 const BluetoothUUID& characteristic_uuid);

    GattDescriptor _fetch_descriptor(const BluetoothUUID& service_uuid, const BluetoothUUID& characteristic_uuid,
                                     const BluetoothUUID& descriptor_uuid);

    void _subscribe(BluetoothUUID const& service, BluetoothUUID const& characteristic,
                    std::function<void(ByteArray payload)> callback, GattCharacteristicProperties property,
                    GattClientCharacteristicConfigurationDescriptorValue descriptor_value);
};

}  // namespace OrbBle

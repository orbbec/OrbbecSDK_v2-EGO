#pragma once

#include <orbble/Exceptions.h>
#include <orbble/Service.h>
#include <orbble/Types.h>

#include <kvn_safe_callback.hpp>
#include "../common/PeripheralBase.h"

#include <types/android/bluetooth/le/ScanResult.h>
#include <bridge/BluetoothGattCallback.h>

#include <condition_variable>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>

namespace OrbBle {

class PeripheralAndroid : public PeripheralBase {
  public:
    PeripheralAndroid(Android::BluetoothDevice device);
    virtual ~PeripheralAndroid();

    virtual void* underlying() const override;

    virtual std::string identifier() override;
    virtual BluetoothAddress address() override;
    virtual BluetoothAddressType address_type() override;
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

    void update_advertising_data(Android::ScanResult scan_result);

  private:
    std::unique_ptr<Android::Bridge::BluetoothGattCallback> _btGattCallback;
    Android::BluetoothDevice _device;
    Android::BluetoothGatt _gatt;
    std::vector<Android::BluetoothGattService> _services;

    int16_t rssi_ = INT16_MIN;
    int16_t tx_power_ = INT16_MIN;
    uint16_t mtu_;
    bool connectable_;

    std::vector<std::string> advertised_services_;
    std::map<uint16_t, kvn::bytearray> manufacturer_data_;

    std::mutex _connection_mutex;
    std::mutex _disconnection_mutex;
    std::condition_variable _connection_cv;
    std::condition_variable _disconnection_cv;

    std::atomic<bool> _connection_callback_received{false};
    std::atomic<bool> _service_discovery_callback_received{false};
    std::atomic<bool> _service_discovery_started{false};
    std::atomic<int> _connection_status{-1};
    std::atomic<int> _connection_state{-1};
    std::atomic<int> _service_discovery_status{-1};

    kvn::safe_callback<void()> callback_on_connected_;
    kvn::safe_callback<void()> callback_on_disconnected_;

    void _configure_gatt_callback();
    void _reset_connection_attempt_state();
    bool _connection_attempt_failed() const;
    std::string _connection_attempt_detail(bool timed_out) const;
    void _close_gatt_noexcept();

    Android::BluetoothGattCharacteristic _fetch_characteristic(const BluetoothUUID& service_uuid,
                                                               const BluetoothUUID& characteristic_uuid);
    Android::BluetoothGattDescriptor _fetch_descriptor(const BluetoothUUID& service_uuid,
                                                       const BluetoothUUID& characteristic_uuid,
                                                       const BluetoothUUID& descriptor_uuid);
};

}  // namespace OrbBle

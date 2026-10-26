#include "PeripheralAndroid.h"

#include "BuildVec.h"
#include "BuilderBase.h"
#include "CharacteristicBase.h"
#include "DescriptorBase.h"
#include "ServiceBase.h"

#include <orbble/Exceptions.h>
#include <orbble/Config.h>
#include <algorithm>
#include <thread>
#include "CommonUtils.h"
#include "LoggingInternal.h"
#include "orbble/Descriptor.h"

using namespace OrbBle;
using namespace std::chrono_literals;

namespace {

constexpr uint16_t kDefaultAttMtu = 23;
constexpr uint16_t kGattHeaderSize = 3;
constexpr int kRequestedAttMtu = 517;
constexpr int kBluetoothStatusSuccess = 0;
constexpr int kBluetoothStatusErrorGattWriteNotAllowed = 200;
constexpr int kBluetoothStatusErrorGattWriteRequestBusy = 201;
constexpr int kBluetoothStatusFailure = -1;
constexpr int kGattStatusPending = -1;
constexpr int kGattStatusStartFailed = -2;
constexpr int kGattStatusInternalFailure = -3;
constexpr int kMaxWriteStartAttempts = 6;
constexpr int kMaxConnectAttempts = 2;
constexpr auto kWriteStartRetryDelay = 150ms;
constexpr auto kConnectAttemptTimeout = 8s;
constexpr auto kConnectRetryDelay = 400ms;

const char* BluetoothWriteStatusName(int status) {
    switch (status) {
        case kBluetoothStatusSuccess:
            return "SUCCESS";
        case 1:
            return "ERROR_BLUETOOTH_NOT_ENABLED";
        case 2:
            return "ERROR_BLUETOOTH_NOT_ALLOWED";
        case 3:
            return "ERROR_DEVICE_NOT_BONDED";
        case kBluetoothStatusErrorGattWriteNotAllowed:
            return "ERROR_GATT_WRITE_NOT_ALLOWED";
        case kBluetoothStatusErrorGattWriteRequestBusy:
            return "ERROR_GATT_WRITE_REQUEST_BUSY";
        case 6:
            return "ERROR_MISSING_BLUETOOTH_CONNECT_PERMISSION";
        case 9:
            return "ERROR_PROFILE_SERVICE_NOT_BOUND";
        case 11:
            return "FEATURE_NOT_SUPPORTED";
        case 30:
            return "FEATURE_NOT_CONFIGURED";
        case 2147483647:
            return "ERROR_UNKNOWN";
        default:
            return "UNKNOWN";
    }
}

std::string FormatBluetoothWriteStatus(int status) {
    return std::to_string(status) + " (" + BluetoothWriteStatusName(status) + ")";
}

template <typename WriteFunc>
int StartGattWriteWithRetry(WriteFunc&& write_func) {
    int write_status = kBluetoothStatusSuccess;
    for (int attempt = 0; attempt < kMaxWriteStartAttempts; ++attempt) {
        write_status = write_func();
        if (write_status == kBluetoothStatusSuccess) {
            return write_status;
        }
        if (write_status != kBluetoothStatusErrorGattWriteRequestBusy || attempt + 1 == kMaxWriteStartAttempts) {
            return write_status;
        }
        std::this_thread::sleep_for(kWriteStartRetryDelay);
    }

    return write_status;
}

}  // namespace

PeripheralAndroid::PeripheralAndroid(Android::BluetoothDevice device) : _device(device) {}

PeripheralAndroid::~PeripheralAndroid() {
    std::lock_guard<std::mutex> lock(_connection_mutex);
    _close_gatt_noexcept();
    _btGattCallback.reset();
}

void PeripheralAndroid::_configure_gatt_callback() {
    _btGattCallback = std::make_unique<Android::Bridge::BluetoothGattCallback>();
    _btGattCallback->set_callback_onConnectionStateChange([this](int status, int new_state) {
        std::lock_guard<std::mutex> lock(_connection_mutex);
        _connection_callback_received = true;
        _connection_status = status;
        _connection_state = new_state;

        const bool connected = status == kBluetoothStatusSuccess && new_state == 2;
        if (connected) {
            bool discovery_started = false;
            try {
                discovery_started = _gatt.discoverServices();
            } catch (const std::exception& ex) {
                ORBBLE_LOG_ERROR(std::string("Failed to start Android GATT service discovery: ") + ex.what());
            }
            _service_discovery_started = discovery_started;
            if (!discovery_started) {
                _service_discovery_status = kGattStatusStartFailed;
                ORBBLE_LOG_ERROR("Android BluetoothGatt.discoverServices() returned false");
                _connection_cv.notify_all();
            }
        } else {
            SAFE_CALLBACK_CALL(callback_on_disconnected_);
            _connection_cv.notify_all();
            _disconnection_cv.notify_all();
        }
    });

    _btGattCallback->set_callback_onServicesDiscovered([this](int status) {
        std::lock_guard<std::mutex> lock(_connection_mutex);
        _service_discovery_callback_received = true;
        _service_discovery_status = status;
        if (status == kBluetoothStatusSuccess) {
            try {
                _services = _gatt.getServices();
            } catch (const std::exception& ex) {
                _service_discovery_status = kGattStatusInternalFailure;
                _btGattCallback->services_discovered = false;
                ORBBLE_LOG_ERROR(std::string("Failed to read discovered Android GATT services: ") + ex.what());
            }
        }

        if (_service_discovery_status == kBluetoothStatusSuccess) {
            // Android GATT operations are serialized. Negotiate MTU only after service discovery completes.
            _btGattCallback->set_flag_mtuChangePending();
            try {
                if (!_gatt.requestMtu(kRequestedAttMtu)) {
                    _btGattCallback->clear_flag_mtuChangePending(kDefaultAttMtu, kBluetoothStatusSuccess);
                    ORBBLE_LOG_WARN("Failed to start MTU negotiation; continuing with default ATT MTU 23");
                }
            } catch (const std::exception& ex) {
                _btGattCallback->clear_flag_mtuChangePending(kDefaultAttMtu, kBluetoothStatusSuccess);
                ORBBLE_LOG_WARN(std::string("MTU negotiation could not be started; continuing: ") + ex.what());
            }
            SAFE_CALLBACK_CALL(callback_on_connected_);
        }
        _connection_cv.notify_all();
    });
}

void PeripheralAndroid::_reset_connection_attempt_state() {
    _services.clear();
    _connection_callback_received = false;
    _service_discovery_callback_received = false;
    _service_discovery_started = false;
    _connection_status = kGattStatusPending;
    _connection_state = kGattStatusPending;
    _service_discovery_status = kGattStatusPending;
}

bool PeripheralAndroid::_connection_attempt_failed() const {
    if (_service_discovery_status == kGattStatusStartFailed ||
        _service_discovery_status == kGattStatusInternalFailure) {
        return true;
    }
    if (_service_discovery_callback_received && _service_discovery_status != kBluetoothStatusSuccess) {
        return true;
    }
    return _connection_callback_received &&
           (_connection_status != kBluetoothStatusSuccess || _connection_state != 2);
}

std::string PeripheralAndroid::_connection_attempt_detail(bool timed_out) const {
    return fmt::format(
        "{} (connectionCallbackReceived={}, connectionStatus={}, connectionState={}, "
        "serviceDiscoveryStarted={}, serviceCallbackReceived={}, serviceStatus={})",
        timed_out ? "Android GATT connection timed out" : "Android GATT connection failed",
        _connection_callback_received.load(), _connection_status.load(), _connection_state.load(),
        _service_discovery_started.load(), _service_discovery_callback_received.load(),
        _service_discovery_status.load());
}

void PeripheralAndroid::_close_gatt_noexcept() {
    if (!_gatt.getObject()) {
        return;
    }
    try {
        _gatt.disconnect();
    } catch (...) {
    }
    try {
        _gatt.close();
    } catch (...) {
    }
    _gatt = Android::BluetoothGatt();
}

void PeripheralAndroid::update_advertising_data(Android::ScanResult scan_result) {
    rssi_ = scan_result.getRssi();
    tx_power_ = scan_result.getTxPower();
    connectable_ = scan_result.isConnectable();

    auto scan_record = scan_result.getScanRecord();
    auto service_uuids = scan_record.getServiceUuids();
    for (auto& service_uuid : service_uuids) {
        if (std::find(advertised_services_.begin(), advertised_services_.end(), service_uuid) ==
            advertised_services_.end()) {
            advertised_services_.push_back(service_uuid);
        }
    }

    manufacturer_data_ = scan_record.getManufacturerData();
}

void* PeripheralAndroid::underlying() const { return nullptr; }

std::string PeripheralAndroid::identifier() { return _device.getName(); }

BluetoothAddress PeripheralAndroid::address() { return BluetoothAddress(_device.getAddress()); }

BluetoothAddressType PeripheralAndroid::address_type() {
    // TODO: This is only available on API level 35 and above, so we're forced to return UNSPECIFIED
    return BluetoothAddressType::UNSPECIFIED;
    // switch (_device.getAddressType()) {
    //     case Android::BluetoothDevice::ADDRESS_TYPE_PUBLIC:
    //         return BluetoothAddressType::PUBLIC;
    //     case Android::BluetoothDevice::ADDRESS_TYPE_RANDOM:
    //         return BluetoothAddressType::RANDOM;
    //     default:
    //         return BluetoothAddressType::UNSPECIFIED;
    // }
}

int16_t PeripheralAndroid::rssi() { return rssi_; }

int16_t PeripheralAndroid::tx_power() { return tx_power_; }

uint16_t PeripheralAndroid::mtu() {
    if (!is_connected()) {
        return 0;
    }

    const uint16_t negotiated_att_mtu = _btGattCallback->mtu;
    if (negotiated_att_mtu <= kGattHeaderSize) {
        return 0;
    }

    return negotiated_att_mtu - kGattHeaderSize;
}

void PeripheralAndroid::connect() {
    std::string first_attempt_error;
    std::string last_attempt_error;
    for (int attempt = 0; attempt < kMaxConnectAttempts; ++attempt) {
        {
            std::lock_guard<std::mutex> lock(_connection_mutex);
            _close_gatt_noexcept();
            _btGattCallback.reset();
            _reset_connection_attempt_state();
            _configure_gatt_callback();

            try {
                _gatt = _device.connectGatt(false, *_btGattCallback);
                if (!_gatt.getObject()) {
                    throw std::runtime_error("Android BluetoothDevice.connectGatt() returned null");
                }
            } catch (const std::exception& ex) {
                last_attempt_error = std::string("Failed to start Android GATT connection: ") + ex.what();
            }
        }

        if (last_attempt_error.empty()) {
            std::unique_lock<std::mutex> lock(_connection_mutex);
            const bool completed = _connection_cv.wait_for(lock, kConnectAttemptTimeout, [this]() {
                return is_connected() || _connection_attempt_failed();
            });
            if (completed && is_connected()) {
                lock.unlock();
                try {
                    _btGattCallback->wait_flag_mtuChangePending();
                    ORBBLE_LOG_INFO("Negotiated ATT MTU " + std::to_string(_btGattCallback->mtu.load()) +
                                       ", payload MTU " + std::to_string(mtu()));
                } catch (const std::exception& ex) {
                    ORBBLE_LOG_WARN(std::string("MTU negotiation did not complete; continuing: ") + ex.what());
                }
                if (Config::Android::connection_priority_request !=
                    Config::Android::ConnectionPriorityRequest::DISABLED) {
                    try {
                        if (!_gatt.requestConnectionPriority(
                                static_cast<int>(Config::Android::connection_priority_request))) {
                            ORBBLE_LOG_WARN("Failed to request Android BLE connection priority; continuing");
                        }
                    } catch (const std::exception& ex) {
                        ORBBLE_LOG_WARN(std::string("Connection priority request failed; continuing: ") +
                                           ex.what());
                    }
                }
                return;
            }
            last_attempt_error = _connection_attempt_detail(!completed);
            _close_gatt_noexcept();
            _btGattCallback.reset();
        } else {
            std::lock_guard<std::mutex> lock(_connection_mutex);
            _close_gatt_noexcept();
            _btGattCallback.reset();
        }

        if (attempt == 0) {
            first_attempt_error = last_attempt_error;
            ORBBLE_LOG_WARN("Android GATT first connection attempt failed; retrying with a fresh GATT object: " +
                               first_attempt_error);
            std::this_thread::sleep_for(kConnectRetryDelay);
            last_attempt_error.clear();
        }
    }

    throw OrbBle::Exception::OperationFailed("Failed to connect to device after 2 attempts. First attempt: " +
                                                first_attempt_error + "; second attempt: " + last_attempt_error);
}

void PeripheralAndroid::disconnect() {
    if (!_gatt.getObject()) {
        return;
    }
    _gatt.disconnect();

    // Wait for the disconnection to be confirmed.
    std::unique_lock<std::mutex> lock(_disconnection_mutex);
    bool disconnected = _disconnection_cv.wait_for(lock, 8s, [this]() { return !is_connected(); });
    if (!disconnected) {
        _close_gatt_noexcept();
        throw OrbBle::Exception::OperationFailed("Failed to disconnect from device");
    }
    _gatt.close();
    _gatt = Android::BluetoothGatt();
}

bool PeripheralAndroid::is_connected() {
    return _btGattCallback && _btGattCallback->connected && _btGattCallback->services_discovered;
}

bool PeripheralAndroid::is_connectable() { return connectable_; }

bool PeripheralAndroid::is_paired() { return _device.getBondState() == Android::BluetoothDevice::BOND_BONDED; }

void PeripheralAndroid::unpair() {
    // IMPORTANT: This is a non-public API call, which might be blacklisted by the Android OS in the future.
    // NOTE: Doesn't seem to work, needs further investigation.
    //_device.removeBond();
}

SharedPtrVector<ServiceBase> PeripheralAndroid::available_services() {
    SharedPtrVector<ServiceBase> service_list;
    for (auto service : _services) {
        // Build the list of characteristics for the service.
        SharedPtrVector<CharacteristicBase> characteristic_list;
        for (auto characteristic : service.getCharacteristics()) {
            // Build the list of descriptors for the characteristic.
            SharedPtrVector<DescriptorBase> descriptor_list;
            for (auto descriptor : characteristic.getDescriptors()) {
                descriptor_list.push_back(std::make_shared<DescriptorBase>(descriptor.getUuid()));
            }

            int flags = characteristic.getProperties();

            bool can_read = flags & Android::BluetoothGattCharacteristic::PROPERTY_READ;
            bool can_write_request = flags & Android::BluetoothGattCharacteristic::PROPERTY_WRITE;
            bool can_write_command = flags & Android::BluetoothGattCharacteristic::PROPERTY_WRITE_NO_RESPONSE;
            bool can_notify = flags & Android::BluetoothGattCharacteristic::PROPERTY_NOTIFY;
            bool can_indicate = flags & Android::BluetoothGattCharacteristic::PROPERTY_INDICATE;

            characteristic_list.push_back(
                std::make_shared<CharacteristicBase>(characteristic.getUuid(), descriptor_list, can_read,
                                                     can_write_request, can_write_command, can_notify, can_indicate));
        }

        service_list.push_back(std::make_shared<ServiceBase>(service.getUuid(), characteristic_list));
    }

    return service_list;
}

SharedPtrVector<ServiceBase> PeripheralAndroid::advertised_services() {
    SharedPtrVector<ServiceBase> service_list;
    for (auto& service_uuid : advertised_services_) {
        service_list.push_back(std::make_shared<ServiceBase>(service_uuid));
    }
    return service_list;
}

std::map<uint16_t, ByteArray> PeripheralAndroid::manufacturer_data() { return manufacturer_data_; }

ByteArray PeripheralAndroid::read(BluetoothUUID const& service, BluetoothUUID const& characteristic) {
    ORBBLE_LOG_INFO("Reading characteristic " + characteristic);

    auto characteristic_obj = _fetch_characteristic(service, characteristic);

    _btGattCallback->set_flag_characteristicReadPending(characteristic_obj.getObject());
    if (!_gatt.readCharacteristic(characteristic_obj)) {
        throw OrbBle::Exception::OperationFailed("Failed to read characteristic " + characteristic);
    }

    auto value = _btGattCallback->wait_flag_characteristicReadPending(characteristic_obj.getObject());
    return ByteArray(value);
}

void PeripheralAndroid::write_request(BluetoothUUID const& service, BluetoothUUID const& characteristic,
                                      ByteArray const& data) {
    auto characteristic_obj = _fetch_characteristic(service, characteristic);
    const std::vector<uint8_t> payload(data.begin(), data.end());
    ORBBLE_LOG_INFO("Writing request to characteristic " + characteristic + " payload_len=" +
                       std::to_string(payload.size()) + " mtu=" + std::to_string(mtu()));

    _btGattCallback->set_flag_characteristicWritePending(characteristic_obj.getObject());
    const int write_status = StartGattWriteWithRetry([&]() {
        return _gatt.writeCharacteristic(
            characteristic_obj, payload, Android::BluetoothGattCharacteristic::WRITE_TYPE_DEFAULT);
    });
    if (write_status != kBluetoothStatusSuccess) {
        throw OrbBle::Exception::OperationFailed(
            "Failed to write characteristic " + characteristic + " with status " +
            FormatBluetoothWriteStatus(write_status) + ", payload_len=" + std::to_string(payload.size()) +
            ", mtu=" + std::to_string(mtu()));
    }
    _btGattCallback->wait_flag_characteristicWritePending(characteristic_obj.getObject());
}

void PeripheralAndroid::write_command(BluetoothUUID const& service, BluetoothUUID const& characteristic,
                                      ByteArray const& data) {
    auto characteristic_obj = _fetch_characteristic(service, characteristic);
    const std::vector<uint8_t> payload(data.begin(), data.end());
    ORBBLE_LOG_INFO("Writing command to characteristic " + characteristic + " payload_len=" +
                       std::to_string(payload.size()) + " mtu=" + std::to_string(mtu()));

    _btGattCallback->set_flag_characteristicWritePending(characteristic_obj.getObject());
    const int write_status = StartGattWriteWithRetry([&]() {
        return _gatt.writeCharacteristic(
            characteristic_obj, payload, Android::BluetoothGattCharacteristic::WRITE_TYPE_NO_RESPONSE);
    });
    if (write_status != kBluetoothStatusSuccess) {
        throw OrbBle::Exception::OperationFailed(
            "Failed to write characteristic " + characteristic + " with status " +
            FormatBluetoothWriteStatus(write_status) + ", payload_len=" + std::to_string(payload.size()) +
            ", mtu=" + std::to_string(mtu()));
    }
    _btGattCallback->wait_flag_characteristicWritePending(characteristic_obj.getObject());
}

void PeripheralAndroid::notify(BluetoothUUID const& service, BluetoothUUID const& characteristic,
                               std::function<void(ByteArray payload)> callback) {
    ORBBLE_LOG_INFO("Subscribing to characteristic " + characteristic);

    auto characteristic_obj = _fetch_characteristic(service, characteristic);
    auto descriptor_obj = _fetch_descriptor(service, characteristic,
                                            Android::BluetoothGattDescriptor::CLIENT_CHARACTERISTIC_CONFIG);

    _btGattCallback->set_callback_onCharacteristicChanged(characteristic_obj.getObject(),
                                                         [callback](std::vector<uint8_t> data) {
                                                             ByteArray payload(data);
                                                             callback(payload);
                                                         });
    bool success = _gatt.setCharacteristicNotification(characteristic_obj, true);
    if (!success) {
        throw OrbBle::Exception::OperationFailed("Failed to subscribe to characteristic " + characteristic);
    }

    _btGattCallback->set_flag_descriptorWritePending(descriptor_obj.getObject());
    const int descriptor_status =
        _gatt.writeDescriptor(descriptor_obj, Android::BluetoothGattDescriptor::ENABLE_NOTIFICATION_VALUE);
    if (descriptor_status != 0) {
        throw OrbBle::Exception::OperationFailed(
            "Failed to write descriptor for characteristic " + characteristic + " with status " +
            std::to_string(descriptor_status));
    }
    _btGattCallback->wait_flag_descriptorWritePending(descriptor_obj.getObject());
}

void PeripheralAndroid::indicate(BluetoothUUID const& service, BluetoothUUID const& characteristic,
                                 std::function<void(ByteArray payload)> callback) {
    ORBBLE_LOG_INFO("Subscribing to characteristic " + characteristic);

    auto characteristic_obj = _fetch_characteristic(service, characteristic);
    auto descriptor_obj = _fetch_descriptor(service, characteristic,
                                            Android::BluetoothGattDescriptor::CLIENT_CHARACTERISTIC_CONFIG);

    _btGattCallback->set_callback_onCharacteristicChanged(characteristic_obj.getObject(),
                                                         [callback](std::vector<uint8_t> data) {
                                                             ByteArray payload(data);
                                                             callback(payload);
                                                         });
    bool success = _gatt.setCharacteristicNotification(characteristic_obj, true);
    if (!success) {
        throw OrbBle::Exception::OperationFailed("Failed to subscribe to characteristic " + characteristic);
    }

    _btGattCallback->set_flag_descriptorWritePending(descriptor_obj.getObject());
    const int descriptor_status =
        _gatt.writeDescriptor(descriptor_obj, Android::BluetoothGattDescriptor::ENABLE_INDICATION_VALUE);
    if (descriptor_status != 0) {
        throw OrbBle::Exception::OperationFailed(
            "Failed to write descriptor for characteristic " + characteristic + " with status " +
            std::to_string(descriptor_status));
    }
    _btGattCallback->wait_flag_descriptorWritePending(descriptor_obj.getObject());
}

void PeripheralAndroid::unsubscribe(BluetoothUUID const& service, BluetoothUUID const& characteristic) {
    ORBBLE_LOG_INFO("Unsubscribing from characteristic " + characteristic);

    auto characteristic_obj = _fetch_characteristic(service, characteristic);
    auto descriptor_obj = _fetch_descriptor(service, characteristic,
                                            Android::BluetoothGattDescriptor::CLIENT_CHARACTERISTIC_CONFIG);

    _btGattCallback->set_flag_descriptorWritePending(descriptor_obj.getObject());
    const int descriptor_status =
        _gatt.writeDescriptor(descriptor_obj, Android::BluetoothGattDescriptor::DISABLE_NOTIFICATION_VALUE);
    if (descriptor_status != 0) {
        throw OrbBle::Exception::OperationFailed(
            "Failed to write descriptor for characteristic " + characteristic + " with status " +
            std::to_string(descriptor_status));
    }
    _btGattCallback->wait_flag_descriptorWritePending(descriptor_obj.getObject());

    _btGattCallback->clear_callback_onCharacteristicChanged(characteristic_obj.getObject());
    bool success = _gatt.setCharacteristicNotification(characteristic_obj, false);
    if (!success) {
        throw OrbBle::Exception::OperationFailed("Failed to unsubscribe from characteristic " + characteristic);
    }
}

ByteArray PeripheralAndroid::read(BluetoothUUID const& service, BluetoothUUID const& characteristic,
                                  BluetoothUUID const& descriptor) {
    ORBBLE_LOG_INFO("Reading descriptor " + descriptor);

    auto descriptor_obj = _fetch_descriptor(service, characteristic, descriptor);

    _btGattCallback->set_flag_descriptorReadPending(descriptor_obj.getObject());
    if (!_gatt.readDescriptor(descriptor_obj)) {
        throw OrbBle::Exception::OperationFailed("Failed to read descriptor " + descriptor);
    }

    auto value = _btGattCallback->wait_flag_descriptorReadPending(descriptor_obj.getObject());
    return ByteArray(value);
}

void PeripheralAndroid::write(BluetoothUUID const& service, BluetoothUUID const& characteristic,
                              BluetoothUUID const& descriptor, ByteArray const& data) {
    ORBBLE_LOG_INFO("Writing descriptor " + descriptor);

    auto descriptor_obj = _fetch_descriptor(service, characteristic, descriptor);

    const std::vector<uint8_t> payload(data.begin(), data.end());

    _btGattCallback->set_flag_descriptorWritePending(descriptor_obj.getObject());
    const int descriptor_status = _gatt.writeDescriptor(descriptor_obj, payload);
    if (descriptor_status != 0) {
        throw OrbBle::Exception::OperationFailed(
            "Failed to write descriptor " + descriptor + " with status " + std::to_string(descriptor_status));
    }
    _btGattCallback->wait_flag_descriptorWritePending(descriptor_obj.getObject());
}

void PeripheralAndroid::set_callback_on_connected(std::function<void()> on_connected) {
    if (on_connected) {
        callback_on_connected_.load(std::move(on_connected));
    } else {
        callback_on_connected_.unload();
    }
}

void PeripheralAndroid::set_callback_on_disconnected(std::function<void()> on_disconnected) {
    if (on_disconnected) {
        callback_on_disconnected_.load(std::move(on_disconnected));
    } else {
        callback_on_disconnected_.unload();
    }
}

// NOTE: This approach to retrieve the characteristic and descriptor objects is not ideal, as it involves
//       iterating on Java objects and returning a copy of the desired object. This will be improved in the future
//       if performance becomes a bottleneck.
Android::BluetoothGattCharacteristic PeripheralAndroid::_fetch_characteristic(
    const BluetoothUUID& service_uuid, const BluetoothUUID& characteristic_uuid) {
    for (auto& service : _services) {
        if (service.getUuid() == service_uuid) {
            for (auto& characteristic : service.getCharacteristics()) {
                if (characteristic.getUuid() == characteristic_uuid) {
                    return characteristic;
                }
            }
            throw OrbBle::Exception::CharacteristicNotFound(characteristic_uuid);
        }
    }
    throw OrbBle::Exception::ServiceNotFound(service_uuid);
}

Android::BluetoothGattDescriptor PeripheralAndroid::_fetch_descriptor(const BluetoothUUID& service_uuid,
                                                                      const BluetoothUUID& characteristic_uuid,
                                                                      const BluetoothUUID& descriptor_uuid) {
    for (auto& service : _services) {
        if (service.getUuid() == service_uuid) {
            for (auto& characteristic : service.getCharacteristics()) {
                if (characteristic.getUuid() == characteristic_uuid) {
                    for (auto& descriptor : characteristic.getDescriptors()) {
                        if (descriptor.getUuid() == descriptor_uuid) {
                            return descriptor;
                        }
                    }
                    throw OrbBle::Exception::DescriptorNotFound(descriptor_uuid);
                }
            }
            throw OrbBle::Exception::CharacteristicNotFound(characteristic_uuid);
        }
    }
    throw OrbBle::Exception::ServiceNotFound(service_uuid);
}

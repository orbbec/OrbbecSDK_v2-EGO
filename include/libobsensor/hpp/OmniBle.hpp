// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include <libobsensor/h/OmniBle.h>

#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ob {
namespace ble {

class Error : public std::runtime_error {
public:
    Error(OmniBleStatus status, const std::string &message) : std::runtime_error(message), status_(status) {}

    OmniBleStatus status() const noexcept {
        return status_;
    }

private:
    OmniBleStatus status_;
};

namespace detail {

inline std::string lastError(OmniBleHandle handle) {
    size_t size = 0;
    if(!handle || omnible_get_last_error(handle, nullptr, 0, &size) != OMNIBLE_STATUS_OK || size == 0) {
        return {};
    }
    std::string message(size, '\0');
    if(omnible_get_last_error(handle, &message[0], size, &size) != OMNIBLE_STATUS_OK) {
        return {};
    }
    message.resize(size > 0 ? size - 1 : 0);
    return message;
}

inline void check(OmniBleStatus status, OmniBleHandle handle, const char *operation) {
    if(status == OMNIBLE_STATUS_OK) {
        return;
    }
    std::string       message = std::string(operation) + " failed (status " + std::to_string(static_cast<int>(status)) + ")";
    const std::string reason  = lastError(handle);
    if(!reason.empty()) {
        message += ": " + reason;
    }
    throw Error(status, message);
}

template <typename T> inline std::vector<T> copyArray(const T *data, size_t count) {
    if(count == 0) {
        return {};
    }
    if(!data) {
        throw std::runtime_error("OmniBle returned a null array with a nonzero count");
    }
    return std::vector<T>(data, data + count);
}

template <typename T, typename Fetch> inline std::vector<T> collect(Fetch fetch, OmniBleHandle handle, const char *operation) {
    size_t count = 0;
    check(fetch(nullptr, &count), handle, operation);
    for(int attempt = 0; attempt < 3; ++attempt) {
        if(count == 0) {
            return {};
        }
        std::vector<T>      items(count);
        size_t              capacity = items.size();
        const OmniBleStatus status   = fetch(items.data(), &capacity);
        if(status == OMNIBLE_STATUS_BUFFER_TOO_SMALL) {
            count = capacity;
            continue;
        }
        check(status, handle, operation);
        items.resize(capacity);
        return items;
    }
    throw Error(OMNIBLE_STATUS_BUFFER_TOO_SMALL, std::string(operation) + " results kept changing during collection");
}

template <typename T> using OwnedArray = std::unique_ptr<T, void (*)(void *)>;

template <typename Callback> struct CallbackState {
    const Callback    *callback;
    std::exception_ptr error;
    std::mutex         mutex;

    void recordException() noexcept {
        std::lock_guard<std::mutex> lock(mutex);
        if(!error) {
            error = std::current_exception();
        }
    }
};

}  // namespace detail

struct BatchResult {
    OmniBleStatus                            status;
    std::vector<OmniBleBatchProvisionResult> devices;
};

struct ProtocolResult {
    OmniBleProtocolResponseInfo info;
    std::vector<uint8_t>        payload;
};

class ScanSnapshot {
public:
    using ProgressCallback = std::function<void(const OmniBleBatchProvisionResult &)>;

    explicit ScanSnapshot(int scanTimeoutMs = 0) : handle_(nullptr) {
        detail::check(omnible_create_scan_snapshot(scanTimeoutMs, &handle_), nullptr, "omnible_create_scan_snapshot");
    }

    ~ScanSnapshot() noexcept {
        omnible_destroy_scan_snapshot(handle_);
    }

    ScanSnapshot(const ScanSnapshot &)            = delete;
    ScanSnapshot &operator=(const ScanSnapshot &) = delete;

    ScanSnapshot(ScanSnapshot &&other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }

    ScanSnapshot &operator=(ScanSnapshot &&other) noexcept {
        if(this != &other) {
            omnible_destroy_scan_snapshot(handle_);
            handle_       = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    // Borrowed handle; ownership remains with this object.
    OmniBleScanSnapshot nativeHandle() const noexcept {
        return handle_;
    }

    std::vector<OmniBleDeviceInfo> devices() const {
        return detail::collect<OmniBleDeviceInfo>(
            [this](OmniBleDeviceInfo *items, size_t *count) { return omnible_get_scan_snapshot_devices(handle_, items, count); }, nullptr,
            "omnible_get_scan_snapshot_devices");
    }

    std::pair<size_t, size_t> refresh(int scanTimeoutMs = 0) {
        size_t refreshed = 0;
        size_t missing   = 0;
        detail::check(omnible_refresh_scan_snapshot(handle_, scanTimeoutMs, &refreshed, &missing), nullptr, "omnible_refresh_scan_snapshot");
        return std::make_pair(refreshed, missing);
    }

    // A failed device does not discard the other devices' terminal results.
    BatchResult provisionWifiBatch(const std::vector<size_t> &deviceIndices, const std::string &ssid, const std::string &password, size_t connectionLimit = 0,
                                   const ProgressCallback &callback = ProgressCallback()) const {
        OmniBleBatchProvisionRequest request = { deviceIndices.empty() ? nullptr : deviceIndices.data(), deviceIndices.size(), ssid.c_str(), password.c_str(),
                                                 connectionLimit };
        BatchResult                  result  = { OMNIBLE_STATUS_OK, std::vector<OmniBleBatchProvisionResult>(deviceIndices.size()) };
        size_t                       count   = result.devices.size();
        detail::CallbackState<ProgressCallback> state = { &callback, nullptr, {} };
        result.status = omnible_provision_wifi_batch(handle_, &request, result.devices.empty() ? nullptr : result.devices.data(), &count,
                                                     callback ? &ScanSnapshot::progressCallback : nullptr, callback ? &state : nullptr);
        if(state.error) {
            std::rethrow_exception(state.error);
        }
        if(result.status != OMNIBLE_STATUS_OK && count == 0) {
            detail::check(result.status, nullptr, "omnible_provision_wifi_batch");
        }
        result.devices.resize(count);
        return result;
    }

private:
    static void progressCallback(const OmniBleBatchProvisionResult *result, void *userData) noexcept {
        auto &state = *static_cast<detail::CallbackState<ProgressCallback> *>(userData);
        try {
            (*state.callback)(*result);
        }
        catch(...) {
            state.recordException();
        }
    }

    OmniBleScanSnapshot handle_;
};

class Session {
public:
    using ScanCallback = std::function<void(const OmniBleDeviceInfo &, OmniBleScanEventType)>;

    Session() : handle_(nullptr) {
        detail::check(omnible_create(&handle_), nullptr, "omnible_create");
    }

    ~Session() noexcept {
        omnible_destroy(handle_);
    }

    Session(const Session &)            = delete;
    Session &operator=(const Session &) = delete;

    Session(Session &&other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }

    Session &operator=(Session &&other) noexcept {
        if(this != &other) {
            omnible_destroy(handle_);
            handle_       = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    // Borrowed handle; ownership remains with this object.
    OmniBleHandle nativeHandle() const noexcept {
        return handle_;
    }

    void connectByName(const std::string &name, int scanTimeoutMs = 0) {
        detail::check(omnible_connect_by_name(handle_, name.c_str(), scanTimeoutMs), handle_, "omnible_connect_by_name");
    }

    void connectByAddress(const std::string &address, int scanTimeoutMs = 0) {
        detail::check(omnible_connect_by_address(handle_, address.c_str(), scanTimeoutMs), handle_, "omnible_connect_by_address");
    }

    void connectFromSnapshot(const ScanSnapshot &snapshot, size_t deviceIndex) {
        detail::check(omnible_connect_from_scan_snapshot(handle_, snapshot.nativeHandle(), deviceIndex), handle_, "omnible_connect_from_scan_snapshot");
    }

    void disconnect() {
        detail::check(omnible_disconnect(handle_), handle_, "omnible_disconnect");
    }

    bool isConnected() const {
        int connected = 0;
        detail::check(omnible_is_connected(handle_, &connected), handle_, "omnible_is_connected");
        return connected != 0;
    }

    uint16_t mtu() const {
        uint16_t value = 0;
        detail::check(omnible_get_mtu(handle_, &value), handle_, "omnible_get_mtu");
        return value;
    }

    std::vector<OmniBleDeviceInfo> scanDevices(int scanTimeoutMs = 0) {
        return detail::collect<OmniBleDeviceInfo>(
            [this, scanTimeoutMs](OmniBleDeviceInfo *items, size_t *count) { return omnible_scan_devices(handle_, scanTimeoutMs, items, count); }, handle_,
            "omnible_scan_devices");
    }

    std::vector<OmniBleDeviceInfo> scanDevicesRealtime(int scanTimeoutMs, const ScanCallback &callback) {
        OmniBleDeviceInfo                  *items = nullptr;
        size_t                              count = 0;
        detail::CallbackState<ScanCallback> state = { &callback, nullptr, {} };
        const OmniBleStatus                 status =
            omnible_scan_devices_realtime(handle_, scanTimeoutMs, callback ? &Session::scanCallback : nullptr, callback ? &state : nullptr, &items, &count);
        detail::OwnedArray<OmniBleDeviceInfo> owner(items, &omnible_free_memory);
        if(state.error) {
            std::rethrow_exception(state.error);
        }
        detail::check(status, handle_, "omnible_scan_devices_realtime");
        return detail::copyArray(items, count);
    }

    std::vector<OmniBleCharacteristicInfo> characteristics() const {
        return detail::collect<OmniBleCharacteristicInfo>(
            [this](OmniBleCharacteristicInfo *items, size_t *count) { return omnible_list_characteristics(handle_, items, count); }, handle_,
            "omnible_list_characteristics");
    }

    std::vector<uint8_t> read(const std::string &serviceUuid, const std::string &characteristicUuid) const {
        uint8_t                    *data   = nullptr;
        size_t                      size   = 0;
        const OmniBleStatus         status = omnible_read(handle_, serviceUuid.c_str(), characteristicUuid.c_str(), &data, &size);
        detail::OwnedArray<uint8_t> owner(data, &omnible_free_memory);
        detail::check(status, handle_, "omnible_read");
        return detail::copyArray(data, size);
    }

    void writeRequest(const std::string &serviceUuid, const std::string &characteristicUuid, const std::vector<uint8_t> &data) {
        detail::check(omnible_write_request(handle_, serviceUuid.c_str(), characteristicUuid.c_str(), data.empty() ? nullptr : data.data(), data.size()),
                      handle_, "omnible_write_request");
    }

    void writeCommand(const std::string &serviceUuid, const std::string &characteristicUuid, const std::vector<uint8_t> &data) {
        detail::check(omnible_write_command(handle_, serviceUuid.c_str(), characteristicUuid.c_str(), data.empty() ? nullptr : data.data(), data.size()),
                      handle_, "omnible_write_command");
    }

    void configureChannel(const OmniBleProtocolChannelConfig &config) {
        detail::check(omnible_protocol_configure_channel(handle_, &config), handle_, "omnible_protocol_configure_channel");
    }

    ProtocolResult transceive(uint16_t opcode, const std::vector<uint8_t> &request) {
        ProtocolResult      result = {};
        uint8_t            *data   = nullptr;
        size_t              size   = 0;
        const OmniBleStatus status =
            omnible_protocol_transceive(handle_, opcode, request.empty() ? nullptr : request.data(), request.size(), &data, &size, &result.info);
        detail::OwnedArray<uint8_t> owner(data, &omnible_free_memory);
        detail::check(status, handle_, "omnible_protocol_transceive");
        result.payload = detail::copyArray(data, size);
        return result;
    }

    int32_t getIntProperty(uint32_t propertyId, OmniBleProtocolResponseInfo *info = nullptr) const {
        int32_t value = 0;
        detail::check(omnible_get_int_property(handle_, propertyId, &value, info), handle_, "omnible_get_int_property");
        return value;
    }

    void setIntProperty(uint32_t propertyId, int32_t value, OmniBleProtocolResponseInfo *info = nullptr) {
        detail::check(omnible_set_int_property(handle_, propertyId, value, info), handle_, "omnible_set_int_property");
    }

    std::vector<uint8_t> getStructuredData(uint32_t propertyId, OmniBleProtocolResponseInfo *info = nullptr) const {
        uint8_t                    *data   = nullptr;
        size_t                      size   = 0;
        const OmniBleStatus         status = omnible_get_structured_data(handle_, propertyId, &data, &size, info);
        detail::OwnedArray<uint8_t> owner(data, &omnible_free_memory);
        detail::check(status, handle_, "omnible_get_structured_data");
        return detail::copyArray(data, size);
    }

    void setStructuredData(uint32_t propertyId, const std::vector<uint8_t> &data, OmniBleProtocolResponseInfo *info = nullptr) {
        detail::check(omnible_set_structured_data(handle_, propertyId, data.empty() ? nullptr : data.data(), data.size(), info), handle_,
                      "omnible_set_structured_data");
    }

    OmniBleProtocolResponseInfo setWifiConfig(const std::string &ssid, const std::string &password) {
        OmniBleProtocolResponseInfo info = {};
        detail::check(omnible_set_wifi_config(handle_, ssid.c_str(), password.c_str(), &info), handle_, "omnible_set_wifi_config");
        return info;
    }

    std::string getIpAddress(OmniBleProtocolResponseInfo *info = nullptr) {
        char          buffer[OMNIBLE_IP_FIELD_LENGTH + 1] = {};
        size_t        required                            = 0;
        OmniBleStatus status                              = omnible_get_ip_address(handle_, buffer, sizeof(buffer), &required, info);
        if(status == OMNIBLE_STATUS_BUFFER_TOO_SMALL && required > sizeof(buffer)) {
            std::vector<char> larger(required);
            status = omnible_get_ip_address(handle_, larger.data(), larger.size(), &required, info);
            detail::check(status, handle_, "omnible_get_ip_address");
            return larger.data();
        }
        detail::check(status, handle_, "omnible_get_ip_address");
        return buffer;
    }

    std::vector<uint8_t> waitForNotification(const std::string &serviceUuid, const std::string &characteristicUuid, int timeoutMs = 0) {
        uint8_t                    *data   = nullptr;
        size_t                      size   = 0;
        const OmniBleStatus         status = omnible_wait_for_notification(handle_, serviceUuid.c_str(), characteristicUuid.c_str(), timeoutMs, &data, &size);
        detail::OwnedArray<uint8_t> owner(data, &omnible_free_memory);
        detail::check(status, handle_, "omnible_wait_for_notification");
        return detail::copyArray(data, size);
    }

    std::vector<uint8_t> writeRequestAndWaitForNotification(const std::string &writeService, const std::string &writeCharacteristic,
                                                            const std::vector<uint8_t> &request, const std::string &notifyService,
                                                            const std::string &notifyCharacteristic, int timeoutMs = 0) {
        uint8_t            *data   = nullptr;
        size_t              size   = 0;
        const OmniBleStatus status = omnible_write_request_and_wait_for_notification(
            handle_, writeService.c_str(), writeCharacteristic.c_str(), request.empty() ? nullptr : request.data(), request.size(), notifyService.c_str(),
            notifyCharacteristic.c_str(), timeoutMs, &data, &size);
        detail::OwnedArray<uint8_t> owner(data, &omnible_free_memory);
        detail::check(status, handle_, "omnible_write_request_and_wait_for_notification");
        return detail::copyArray(data, size);
    }

    std::vector<uint8_t> writeCommandAndWaitForNotification(const std::string &writeService, const std::string &writeCharacteristic,
                                                            const std::vector<uint8_t> &request, const std::string &notifyService,
                                                            const std::string &notifyCharacteristic, int timeoutMs = 0) {
        uint8_t            *data   = nullptr;
        size_t              size   = 0;
        const OmniBleStatus status = omnible_write_command_and_wait_for_notification(
            handle_, writeService.c_str(), writeCharacteristic.c_str(), request.empty() ? nullptr : request.data(), request.size(), notifyService.c_str(),
            notifyCharacteristic.c_str(), timeoutMs, &data, &size);
        detail::OwnedArray<uint8_t> owner(data, &omnible_free_memory);
        detail::check(status, handle_, "omnible_write_command_and_wait_for_notification");
        return detail::copyArray(data, size);
    }

    std::vector<uint8_t> writeRequestAndPollRead(const std::string &writeService, const std::string &writeCharacteristic, const std::vector<uint8_t> &request,
                                                 const std::string &readService, const std::string &readCharacteristic, int timeoutMs = 0) {
        uint8_t            *data = nullptr;
        size_t              size = 0;
        const OmniBleStatus status =
            omnible_write_request_and_poll_read(handle_, writeService.c_str(), writeCharacteristic.c_str(), request.empty() ? nullptr : request.data(),
                                                request.size(), readService.c_str(), readCharacteristic.c_str(), timeoutMs, &data, &size);
        detail::OwnedArray<uint8_t> owner(data, &omnible_free_memory);
        detail::check(status, handle_, "omnible_write_request_and_poll_read");
        return detail::copyArray(data, size);
    }

    void startRecording() {
        detail::check(omnible_start_recording(handle_), handle_, "omnible_start_recording");
    }

    void stopRecording() {
        detail::check(omnible_stop_recording(handle_), handle_, "omnible_stop_recording");
    }

    void setRecordingDirectory(const std::string &directory) {
        if(directory.find('\0') != std::string::npos)
            throw std::invalid_argument("Recording directory contains a null character.");
        detail::check(omnible_set_recording_directory(handle_, directory.c_str()), handle_, "omnible_set_recording_directory");
    }

    void setRecordingFileName(const std::string &fileName) {
        if(fileName.find('\0') != std::string::npos)
            throw std::invalid_argument("Recording file name contains a null character.");
        detail::check(omnible_set_recording_file_name(handle_, fileName.c_str()), handle_, "omnible_set_recording_file_name");
    }

    OmniBleWifiConfigResponse configureWifi(const std::string &ssid, const std::string &password, int timeoutMs = 0) {
        OmniBleWifiConfigResponse response = {};
        detail::check(omnible_configure_wifi(handle_, ssid.c_str(), password.c_str(), timeoutMs, &response), handle_, "omnible_configure_wifi");
        return response;
    }

    OmniBleIpResponse requestIp(int timeoutMs = 0) {
        OmniBleIpResponse response = {};
        detail::check(omnible_request_ip(handle_, timeoutMs, &response), handle_, "omnible_request_ip");
        return response;
    }

    std::vector<OmniBleWifiScanResult> scanWifi(const std::string &ssidPrefix      = std::string(),
                                                uint16_t           scanTimeSeconds = OMNIBLE_A003_DEFAULT_SCAN_TIME_SECONDS,
                                                uint16_t fragmentSize = OMNIBLE_A003_FRAGMENT_SIZE, int timeoutMs = 0, uint8_t *deviceStatus = nullptr) {
        OmniBleWifiScanResult *data   = nullptr;
        size_t                 count  = 0;
        const OmniBleStatus    status = omnible_scan_wifi(handle_, ssidPrefix.c_str(), scanTimeSeconds, fragmentSize, timeoutMs, &data, &count, deviceStatus);
        detail::OwnedArray<OmniBleWifiScanResult> owner(data, &omnible_free_memory);
        detail::check(status, handle_, "omnible_scan_wifi");
        return detail::copyArray(data, count);
    }

    void syncWristBluetoothNames(const std::vector<std::string> &names) {
        std::vector<const char *> pointers;
        pointers.reserve(names.size());
        for(const auto &name: names) {
            pointers.push_back(name.c_str());
        }
        detail::check(omnible_sync_wrist_bluetooth_names(handle_, pointers.empty() ? nullptr : pointers.data(), pointers.size()), handle_,
                      "omnible_sync_wrist_bluetooth_names");
    }

    std::string lastError() const {
        return detail::lastError(handle_);
    }

private:
    static void scanCallback(const OmniBleDeviceInfo *device, OmniBleScanEventType eventType, void *userData) noexcept {
        auto &state = *static_cast<detail::CallbackState<ScanCallback> *>(userData);
        try {
            (*state.callback)(*device, eventType);
        }
        catch(...) {
            state.recordException();
        }
    }

    OmniBleHandle handle_;
};

inline void enableDiagnostics(const std::string &logFilePath = std::string(), bool trace = false) {
    omnible_enable_diagnostics(logFilePath.empty() ? nullptr : logFilePath.c_str(), trace ? 1 : 0);
}

#if defined(__ANDROID__)
inline void initializeJavaVm(void *javaVm) {
    detail::check(omnible_android_initialize_java_vm(javaVm), nullptr, "omnible_android_initialize_java_vm");
}
#endif

}  // namespace ble
}  // namespace ob

#pragma once

#include <stdexcept>
#include <string>
#include <utility>

namespace omnible { namespace ble {

enum class ErrorCode {
    InvalidArgument, BluetoothUnavailable, AdapterNotFound, DeviceNotFound,
    NotConnected, Busy, Timeout, Cancelled, NotSupported, OperationFailed
};

class BleError : public std::runtime_error {
public:
    BleError(ErrorCode code, const std::string& message, std::string native_code = {})
        : std::runtime_error(message), code_(code), native_code_(std::move(native_code)) {}
    ErrorCode code() const noexcept { return code_; }
    const std::string& native_code() const noexcept { return native_code_; }
private:
    ErrorCode code_;
    std::string native_code_;
};

} }  // namespace omnible::ble

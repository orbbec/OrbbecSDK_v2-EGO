#pragma once

#include <stdexcept>
#include <string>

#include <orbble/export.h>

#include "Types.h"

namespace OrbBle {

namespace Exception {

class ORBBLE_EXPORT BaseException : public std::runtime_error {
  public:
    BaseException(const std::string& __arg) : std::runtime_error(__arg) {}
};

class ORBBLE_EXPORT NotInitialized : public BaseException {
  public:
    NotInitialized();
};

class ORBBLE_EXPORT NotConnected : public BaseException {
  public:
    NotConnected();
};

class ORBBLE_EXPORT InvalidReference : public BaseException {
  public:
    InvalidReference();
};

class ORBBLE_EXPORT ServiceNotFound : public BaseException {
  public:
    ServiceNotFound(BluetoothUUID uuid);
};

class ORBBLE_EXPORT CharacteristicNotFound : public BaseException {
  public:
    CharacteristicNotFound(BluetoothUUID uuid);
};

class ORBBLE_EXPORT DescriptorNotFound : public BaseException {
  public:
    DescriptorNotFound(BluetoothUUID uuid);
};

class ORBBLE_EXPORT OperationNotSupported : public BaseException {
  public:
    OperationNotSupported();
    OperationNotSupported(const std::string& operation, const BluetoothUUID& characteristic_uuid);
};

class ORBBLE_EXPORT OperationFailed : public BaseException {
  public:
    OperationFailed();
    OperationFailed(const std::string& err_msg);
};

class ORBBLE_EXPORT WinRTException : public BaseException {
  public:
    WinRTException(int32_t err_code, const std::string& err_msg);
};

class ORBBLE_EXPORT CoreBluetoothException : public BaseException {
  public:
    CoreBluetoothException(const std::string& err_msg);
};

}  // namespace Exception

}  // namespace OrbBle

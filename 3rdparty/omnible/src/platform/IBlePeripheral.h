#pragma once

#include "platform/BleTypes.h"
#include "platform/OperationContext.h"

namespace omnible { namespace ble {

class IBlePeripheral {
public:
    virtual ~IBlePeripheral() = default;
    virtual DeviceInfo Info() const = 0;
    virtual void Connect(const OperationContext& context) = 0;
    // Revoke subscriptions and release native resources, including failed connects.
    virtual void Disconnect() = 0;
    virtual bool IsConnected() const = 0;
    virtual std::vector<ServiceInfo> Services(const OperationContext& context) = 0;
    // Preserve each platform's baseline MTU meaning; Apple may report write capacity.
    virtual std::uint16_t GetMtu(const OperationContext& context) = 0;
    virtual Bytes Read(const CharacteristicId& id, const OperationContext& context) = 0;
    virtual void WriteRequest(const CharacteristicId& id, const Bytes& data, const OperationContext& context) = 0;
    virtual void WriteCommand(const CharacteristicId& id, const Bytes& data, const OperationContext& context) = 0;
    virtual void Subscribe(const CharacteristicId& id, SubscriptionMode mode, ValueCallback callback,
                           const OperationContext& context) = 0;
    virtual void Unsubscribe(const CharacteristicId& id) = 0;
};

} }  // namespace omnible::ble

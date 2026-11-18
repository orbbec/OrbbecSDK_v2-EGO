#pragma once

#include "platform/BleTypes.h"
#include "platform/OperationContext.h"

namespace omnible { namespace ble {

class IBleAdapter {
public:
    virtual ~IBleAdapter() = default;
    virtual AdapterInfo Info() const = 0;
    virtual bool IsPowered(const OperationContext& context) = 0;
    virtual void StartScan(ScanCallback callback, const OperationContext& context) = 0;
    // Must revoke callbacks and drain in-flight dispatch even when native stop fails.
    virtual void StopScan() = 0;
    virtual bool IsScanning() const = 0;
    virtual std::vector<PeripheralPtr> ScanResults(const OperationContext& context) = 0;
};

using AdapterPtr = std::shared_ptr<IBleAdapter>;

} }  // namespace omnible::ble

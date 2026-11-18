#pragma once

#include "platform/IBleAdapter.h"
#include <memory>

namespace omnible { namespace ble {

class IBleBackend {
public:
    virtual ~IBleBackend() = default;
    virtual std::string Name() const = 0;
    virtual bool BluetoothAvailable(const OperationContext& context) = 0;
    virtual std::vector<AdapterPtr> Adapters(const OperationContext& context) = 0;
};

using BackendPtr = std::shared_ptr<IBleBackend>;

} }  // namespace omnible::ble

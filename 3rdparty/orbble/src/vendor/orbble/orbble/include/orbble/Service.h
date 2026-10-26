#pragma once

#include <memory>
#include <vector>

#include <orbble/export.h>

#include <orbble/Exceptions.h>
#include <orbble/Types.h>
#include "orbble/Characteristic.h"

namespace OrbBle {

class ServiceBase;

class ORBBLE_EXPORT Service {
  public:
    Service() = default;
    virtual ~Service() = default;

    bool initialized() const;

    BluetoothUUID uuid();
    ByteArray data();
    std::vector<Characteristic> characteristics();

  protected:
    const ServiceBase* operator->() const;
    ServiceBase* operator->();

    std::shared_ptr<ServiceBase> internal_;
};

}  // namespace OrbBle

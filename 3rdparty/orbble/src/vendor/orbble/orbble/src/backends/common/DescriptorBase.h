#pragma once

#include <orbble/Exceptions.h>
#include <orbble/Types.h>

namespace OrbBle {

class DescriptorBase {
  public:
    DescriptorBase(const BluetoothUUID& uuid);
    virtual ~DescriptorBase() = default;

    BluetoothUUID uuid();

  protected:
    BluetoothUUID uuid_;
};

}  // namespace OrbBle

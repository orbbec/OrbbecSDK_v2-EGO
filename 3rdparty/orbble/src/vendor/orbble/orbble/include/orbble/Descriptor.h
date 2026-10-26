#pragma once

#include <memory>

#include <orbble/export.h>

#include <orbble/Exceptions.h>
#include <orbble/Types.h>

namespace OrbBle {

class DescriptorBase;

class ORBBLE_EXPORT Descriptor {
  public:
    Descriptor() = default;
    virtual ~Descriptor() = default;

    bool initialized() const;

    BluetoothUUID uuid();

  protected:
    DescriptorBase* operator->();
    const DescriptorBase* operator->() const;

    std::shared_ptr<DescriptorBase> internal_;
};

}  // namespace OrbBle

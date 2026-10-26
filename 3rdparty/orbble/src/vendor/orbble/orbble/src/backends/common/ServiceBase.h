#pragma once

#include <orbble/Exceptions.h>
#include <orbble/Types.h>
#include <memory>

namespace OrbBle {

class CharacteristicBase;

class ServiceBase {
  public:
    ServiceBase(const BluetoothUUID& uuid);
    ServiceBase(const BluetoothUUID& uuid, const ByteArray& data);
    ServiceBase(const BluetoothUUID& uuid, std::vector<std::shared_ptr<CharacteristicBase>>& characteristics);
    virtual ~ServiceBase() = default;

    BluetoothUUID uuid();
    ByteArray data();
    std::vector<std::shared_ptr<CharacteristicBase>> characteristics();

  protected:
    BluetoothUUID uuid_;
    ByteArray data_;
    std::vector<std::shared_ptr<CharacteristicBase>> characteristics_;
};

}  // namespace OrbBle

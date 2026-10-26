#pragma once

#include <orbdbus_legacy/advanced/Interface.h>
#include <orbdbus_legacy/advanced/InterfaceRegistry.h>

#include "kvn/kvn_safe_callback.hpp"

#include <orbbluez_legacy/Types.h>

#include <string>

namespace OrbBluezLegacy {

class GattCharacteristic1 : public OrbDBusLegacy::Interface {
  public:
    typedef enum { REQUEST = 0, COMMAND } WriteType;

    GattCharacteristic1(std::shared_ptr<OrbDBusLegacy::Connection> conn, std::string path);
    virtual ~GattCharacteristic1();

    // ----- METHODS -----
    void StartNotify();
    void StopNotify();
    void WriteValue(const ByteArray& value, WriteType type);
    ByteArray ReadValue();

    // ----- PROPERTIES -----
    std::string UUID();
    ByteArray Value();
    bool Notifying(bool refresh = true);
    std::vector<std::string> Flags();
    uint16_t MTU();

    // ----- CALLBACKS -----
    kvn::safe_callback<void()> OnValueChanged;

  protected:
    void property_changed(std::string option_name) override;
    void update_value(OrbDBusLegacy::Holder& new_value);

    std::string _uuid;
    ByteArray _value;

  private:
    static const OrbDBusLegacy::AutoRegisterInterface<GattCharacteristic1> registry;
};

}  // namespace OrbBluez

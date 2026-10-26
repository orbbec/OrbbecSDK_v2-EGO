#pragma once

#include <orbdbus_legacy/advanced/Interface.h>
#include <orbdbus_legacy/advanced/InterfaceRegistry.h>

#include "kvn/kvn_safe_callback.hpp"

#include <orbbluez_legacy/Types.h>

#include <string>

namespace OrbBluezLegacy {

class GattDescriptor1 : public OrbDBusLegacy::Interface {
  public:
    GattDescriptor1(std::shared_ptr<OrbDBusLegacy::Connection> conn, std::string path);
    virtual ~GattDescriptor1();

    // ----- METHODS -----
    void WriteValue(const ByteArray& value);
    ByteArray ReadValue();

    // ----- PROPERTIES -----
    std::string UUID();
    ByteArray Value();

    // ----- CALLBACKS -----
    kvn::safe_callback<void()> OnValueChanged;

  protected:
    void property_changed(std::string option_name) override;
    void update_value(OrbDBusLegacy::Holder& new_value);

    std::string _uuid;
    ByteArray _value;

  private:
    static const OrbDBusLegacy::AutoRegisterInterface<GattDescriptor1> registry;
};

}  // namespace OrbBluez

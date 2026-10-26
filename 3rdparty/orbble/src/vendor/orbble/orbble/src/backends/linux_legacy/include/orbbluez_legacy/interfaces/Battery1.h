#pragma once

#include <orbdbus_legacy/advanced/Interface.h>
#include <orbdbus_legacy/advanced/InterfaceRegistry.h>

#include "kvn/kvn_safe_callback.hpp"

#include <string>

namespace OrbBluezLegacy {

class Battery1 : public OrbDBusLegacy::Interface {
  public:
    Battery1(std::shared_ptr<OrbDBusLegacy::Connection> conn, std::string path);
    virtual ~Battery1();

    // ----- METHODS -----

    // ----- PROPERTIES -----
    uint8_t Percentage();

    // ----- CALLBACKS -----
    kvn::safe_callback<void()> OnPercentageChanged;

  protected:
    void property_changed(std::string option_name) override;

  private:
    static const OrbDBusLegacy::AutoRegisterInterface<Battery1> registry;
};

}  // namespace OrbBluez

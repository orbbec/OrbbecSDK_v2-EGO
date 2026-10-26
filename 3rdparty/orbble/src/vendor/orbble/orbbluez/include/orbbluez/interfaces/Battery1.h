#pragma once

#include <orbdbus/advanced/Interface.h>
#include <orbdbus/advanced/InterfaceRegistry.h>

#include "kvn/kvn_safe_callback.hpp"

#include <string>

namespace OrbBluez {

class Battery1 : public OrbDBus::Interface {
  public:
    Battery1(std::shared_ptr<OrbDBus::Connection> conn, std::shared_ptr<OrbDBus::Proxy> proxy);
    virtual ~Battery1();

    // ----- METHODS -----

    // ----- PROPERTIES -----
    Property<uint8_t>& Percentage = property<uint8_t>("Percentage");

  private:
    static const OrbDBus::AutoRegisterInterface<Battery1> registry;
};

}  // namespace OrbBluez

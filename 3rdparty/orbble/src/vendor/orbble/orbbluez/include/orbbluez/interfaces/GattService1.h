#pragma once

#include <orbdbus/advanced/Interface.h>
#include <orbdbus/advanced/InterfaceRegistry.h>
#include <string>

namespace OrbBluez {

class GattService1 : public OrbDBus::Interface {
  public:
    GattService1(std::shared_ptr<OrbDBus::Connection> conn, std::shared_ptr<OrbDBus::Proxy> proxy);
    virtual ~GattService1();

    // ----- METHODS -----

    // ----- PROPERTIES -----
    Property<std::string>& UUID = property<std::string>("UUID");
    Property<bool>& Primary = property<bool>("Primary", false);
    Property<std::vector<std::string>>& Characteristics = property<std::vector<std::string>>("Characteristics");

  private:
    static const OrbDBus::AutoRegisterInterface<GattService1> registry;
};

}  // namespace OrbBluez

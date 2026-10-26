#pragma once
#include <orbdbus/advanced/Interface.h>
#include <orbdbus/advanced/InterfaceRegistry.h>
#include <string>

namespace OrbBluez {

class GattManager1 : public OrbDBus::Interface {

  public:

    // ----- TYPES -----

    // ----- CONSTRUCTORS -----

    GattManager1(std::shared_ptr<OrbDBus::Connection> conn, std::shared_ptr<OrbDBus::Proxy> proxy);
    virtual ~GattManager1();

    // ----- METHODS -----

    void RegisterApplication(std::string application_path);
    void UnregisterApplication(std::string application_path);

    // ----- PROPERTIES -----

  private:
    static const OrbDBus::AutoRegisterInterface<GattManager1> registry;
  
};

}  // namespace OrbBluez
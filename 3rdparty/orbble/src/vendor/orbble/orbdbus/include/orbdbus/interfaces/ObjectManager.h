#pragma once

#include <orbdbus/advanced/Interface.h>
#include <orbdbus/advanced/InterfaceRegistry.h>

#include <kvn/kvn_safe_callback.hpp>

namespace OrbDBus::Interfaces {

class ObjectManager : public Interface {
  public:
    ObjectManager(std::shared_ptr<Connection> conn, std::shared_ptr<Proxy> proxy);
    virtual ~ObjectManager();

    Holder GetManagedObjects();

    // ----- SIGNALS -----
    kvn::safe_callback<void(std::string path, Holder options)> InterfacesAdded;
    kvn::safe_callback<void(std::string path, Holder options)> InterfacesRemoved;

    void message_handle(Message& msg) override;

  private:
    static const OrbDBus::AutoRegisterInterface<ObjectManager> registry;
};

}  // namespace OrbDBus::Interfaces

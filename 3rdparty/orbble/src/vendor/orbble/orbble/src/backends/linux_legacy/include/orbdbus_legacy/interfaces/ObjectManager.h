#pragma once

#include <orbdbus_legacy/advanced/Interface.h>
#include <orbdbus_legacy/advanced/InterfaceRegistry.h>

#include <functional>

namespace OrbDBusLegacy {

class ObjectManager : public Interface {
  public:
    ObjectManager(std::shared_ptr<Connection> conn, std::string bus_name, std::string path);
    virtual ~ObjectManager() = default;

    // Names are made matching the ones from the DBus specification
    Holder GetManagedObjects(bool use_callbacks = false);
    std::function<void(std::string path, Holder options)> InterfacesAdded;
    std::function<void(std::string path, Holder options)> InterfacesRemoved;

    void message_handle(Message& msg) override;

  private:
    static const OrbDBusLegacy::AutoRegisterInterface<ObjectManager> registry;
};

}  // namespace OrbDBusLegacy

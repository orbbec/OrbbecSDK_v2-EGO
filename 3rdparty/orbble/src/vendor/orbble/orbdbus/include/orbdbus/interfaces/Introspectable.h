#pragma once

#include <orbdbus/advanced/Interface.h>
#include <orbdbus/advanced/InterfaceRegistry.h>

namespace OrbDBus::Interfaces {

class Introspectable : public Interface {
  public:
    Introspectable(std::shared_ptr<Connection> conn, std::shared_ptr<Proxy> proxy);
    virtual ~Introspectable();

    std::string Introspect();

    void message_handle(Message& msg) override;

  private:
    static const OrbDBus::AutoRegisterInterface<Introspectable> registry;
};

}  // namespace OrbDBus::Interfaces

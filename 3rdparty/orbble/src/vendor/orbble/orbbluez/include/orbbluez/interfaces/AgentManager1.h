#pragma once

#include <orbdbus/advanced/Interface.h>
#include <orbdbus/advanced/InterfaceRegistry.h>

#include <string>

namespace OrbBluez {

class AgentManager1 : public OrbDBus::Interface {
  public:
    AgentManager1(std::shared_ptr<OrbDBus::Connection> conn, std::shared_ptr<OrbDBus::Proxy> proxy);
    virtual ~AgentManager1();

    // ----- METHODS -----
    void RegisterAgent(std::string agent, std::string capability);
    void RequestDefaultAgent(std::string agent);
    void UnregisterAgent(std::string agent);

  private:
    static const OrbDBus::AutoRegisterInterface<AgentManager1> registry;
};

}  // namespace OrbBluez

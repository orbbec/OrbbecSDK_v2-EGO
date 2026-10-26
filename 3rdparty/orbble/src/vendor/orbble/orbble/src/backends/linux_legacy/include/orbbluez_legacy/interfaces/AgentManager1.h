#pragma once

#include <orbdbus_legacy/advanced/Interface.h>
#include <orbdbus_legacy/advanced/InterfaceRegistry.h>

#include <string>

namespace OrbBluezLegacy {

class AgentManager1 : public OrbDBusLegacy::Interface {
  public:
    AgentManager1(std::shared_ptr<OrbDBusLegacy::Connection> conn, std::string path);
    virtual ~AgentManager1() = default;

    // ----- METHODS -----
    void RegisterAgent(std::string agent, std::string capability);
    void RequestDefaultAgent(std::string agent);
    void UnregisterAgent(std::string agent);

  private:
    static const OrbDBusLegacy::AutoRegisterInterface<AgentManager1> registry;
};

}  // namespace OrbBluezLegacy

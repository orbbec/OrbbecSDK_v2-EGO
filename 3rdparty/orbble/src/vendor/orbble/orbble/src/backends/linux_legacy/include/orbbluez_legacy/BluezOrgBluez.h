#pragma once

#include <orbdbus_legacy/advanced/Proxy.h>

#include <orbbluez_legacy/Adapter.h>
#include <orbbluez_legacy/Agent.h>

#include <orbbluez_legacy/interfaces/AgentManager1.h>

namespace OrbBluezLegacy {

class BluezOrgBluez : public OrbDBusLegacy::Proxy {
  public:
    BluezOrgBluez(std::shared_ptr<OrbDBusLegacy::Connection> conn, const std::string& bus_name, const std::string& path);
    virtual ~BluezOrgBluez() = default;

    void register_agent(std::shared_ptr<Agent> agent);

    std::vector<std::shared_ptr<Adapter>> get_adapters();

  private:
    std::shared_ptr<OrbDBusLegacy::Proxy> path_create(const std::string& path) override;
    std::shared_ptr<AgentManager1> agentmanager1();
};

}  // namespace OrbBluezLegacy

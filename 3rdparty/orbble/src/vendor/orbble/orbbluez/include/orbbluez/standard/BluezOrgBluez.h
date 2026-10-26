#pragma once

#include <orbbluez/interfaces/AgentManager1.h>
#include <orbbluez/standard/Adapter.h>
#include <orbbluez/standard/Agent.h>
#include <orbdbus/advanced/Proxy.h>

namespace OrbBluez {

class BluezOrgBluez : public OrbDBus::Proxy {
  public:
    BluezOrgBluez(std::shared_ptr<OrbDBus::Connection> conn, const std::string& bus_name, const std::string& path);
    virtual ~BluezOrgBluez() = default;

    void register_agent(std::shared_ptr<Agent> agent);

    std::vector<std::shared_ptr<Adapter>> get_adapters();

  private:
    std::shared_ptr<OrbDBus::Proxy> path_create(const std::string& path) override;
    std::shared_ptr<AgentManager1> agentmanager1();
};

}  // namespace OrbBluez

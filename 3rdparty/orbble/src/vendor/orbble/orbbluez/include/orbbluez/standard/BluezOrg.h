#pragma once

#include <orbbluez/standard/Adapter.h>
#include <orbbluez/standard/Agent.h>
#include <orbdbus/advanced/Proxy.h>

namespace OrbBluez {

class BluezOrg : public OrbDBus::Proxy {
  public:
    BluezOrg(std::shared_ptr<OrbDBus::Connection> conn, const std::string& bus_name, const std::string& path);
    virtual ~BluezOrg() = default;

    std::vector<std::shared_ptr<Adapter>> get_adapters();
    void register_agent(std::shared_ptr<Agent> agent);

  private:
    std::shared_ptr<OrbDBus::Proxy> path_create(const std::string& path) override;
};

}  // namespace OrbBluez

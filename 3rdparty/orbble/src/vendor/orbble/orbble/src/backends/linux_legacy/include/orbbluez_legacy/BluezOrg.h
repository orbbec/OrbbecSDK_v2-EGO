#pragma once

#include <orbdbus_legacy/advanced/Proxy.h>

#include <orbbluez_legacy/Adapter.h>
#include <orbbluez_legacy/Agent.h>

namespace OrbBluezLegacy {

class BluezOrg : public OrbDBusLegacy::Proxy {
  public:
    BluezOrg(std::shared_ptr<OrbDBusLegacy::Connection> conn, const std::string& bus_name, const std::string& path);
    virtual ~BluezOrg() = default;

    std::vector<std::shared_ptr<Adapter>> get_adapters();
    void register_agent(std::shared_ptr<Agent> agent);

  private:
    std::shared_ptr<OrbDBusLegacy::Proxy> path_create(const std::string& path) override;
};

}  // namespace OrbBluezLegacy

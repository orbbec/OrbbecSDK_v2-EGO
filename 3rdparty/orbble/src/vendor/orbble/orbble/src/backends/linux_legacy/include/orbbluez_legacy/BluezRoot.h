#pragma once

#include <orbdbus_legacy/advanced/Proxy.h>
#include <orbdbus_legacy/interfaces/ObjectManager.h>

#include <orbbluez_legacy/Adapter.h>
#include <orbbluez_legacy/Agent.h>

#include <vector>

namespace OrbBluezLegacy {

class BluezRoot : public OrbDBusLegacy::Proxy {
  public:

    BluezRoot(std::shared_ptr<OrbDBusLegacy::Connection> conn, const std::string& bus_name, const std::string& path);
    virtual ~BluezRoot() = default;

    void load_managed_objects();

    std::vector<std::shared_ptr<Adapter>> get_adapters();
    std::shared_ptr<Agent> get_agent();
    void register_agent();

  private:
    std::shared_ptr<OrbDBusLegacy::Proxy> path_create(const std::string& path) override;
    std::shared_ptr<OrbDBusLegacy::ObjectManager> object_manager();

    std::shared_ptr<Agent> _agent;
};

}  // namespace OrbBluez

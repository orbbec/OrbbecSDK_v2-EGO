#pragma once

#include <orbbluez/standard/Adapter.h>
#include <orbbluez/standard/Agent.h>
#include <orbdbus/advanced/Proxy.h>
#include <orbdbus/interfaces/ObjectManager.h>
#include <vector>

namespace OrbBluez {

class BluezRoot : public OrbDBus::Proxy {
  public:
    BluezRoot(std::shared_ptr<OrbDBus::Connection> conn, const std::string& bus_name, const std::string& path);
    virtual ~BluezRoot() = default;

    void load_managed_objects();

    std::vector<std::shared_ptr<Adapter>> get_adapters();
    void register_agent(std::shared_ptr<Agent> agent);

    // ----- INTERNAL CALLBACKS -----
    void on_registration() override;

  private:
    std::shared_ptr<OrbDBus::Proxy> path_create(const std::string& path) override;
    std::shared_ptr<OrbDBus::Interfaces::ObjectManager> object_manager();
};

}  // namespace OrbBluez

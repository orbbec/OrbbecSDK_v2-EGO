#pragma once

#include <orbdbus/advanced/Proxy.h>
#include <orbdbus/interfaces/ObjectManager.h>
#include <orbbluez/standard/Service.h>

#include <vector>

namespace OrbBluez {

class ServiceManager : public OrbDBus::Proxy {
  public:

    ServiceManager(std::shared_ptr<OrbDBus::Connection> conn, const std::string& bus_name, const std::string& path);
    virtual ~ServiceManager() = default;

    std::shared_ptr<OrbBluez::Service> service_add(const std::string& name);
    void service_remove(const std::string& path);

    void on_registration() override;

  private:
    std::shared_ptr<OrbDBus::Interfaces::ObjectManager> object_manager();
};

}  // namespace OrbBluez
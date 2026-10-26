#pragma once

#include <orbdbus_legacy/advanced/Proxy.h>

#include <orbbluez_legacy/Characteristic.h>
#include <orbbluez_legacy/interfaces/GattService1.h>

namespace OrbBluezLegacy {

class Service : public OrbDBusLegacy::Proxy {
  public:
    Service(std::shared_ptr<OrbDBusLegacy::Connection> conn, const std::string& bus_name, const std::string& path);
    virtual ~Service() = default;

    std::shared_ptr<Characteristic> get_characteristic(const std::string& uuid);

    // ----- PROPERTIES -----
    std::vector<std::shared_ptr<Characteristic>> characteristics();

    std::string uuid();

  private:
    std::shared_ptr<OrbDBusLegacy::Proxy> path_create(const std::string& path) override;
    std::shared_ptr<GattService1> gattservice1();
};

}  // namespace OrbBluezLegacy

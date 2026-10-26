#pragma once

#include <orbbluez/standard/Characteristic.h>
#include <orbbluez/interfaces/GattService1.h>
#include <orbdbus/interfaces/Properties.h>
#include <orbdbus/advanced/Proxy.h>

namespace OrbBluez {

class Service : public OrbDBus::Proxy {
  public:
    Service(std::shared_ptr<OrbDBus::Connection> conn, const std::string& bus_name, const std::string& path);
    virtual ~Service() = default;

    std::shared_ptr<Characteristic> characteristic_add(const std::string& name);
    void characteristic_remove(const std::string& name);

    std::shared_ptr<Characteristic> get_characteristic(const std::string& uuid);

    // ----- PROPERTIES -----
    std::vector<std::shared_ptr<Characteristic>> characteristics();

    std::string uuid();
    void uuid(const std::string& uuid);

    bool primary();
    void primary(bool primary);

    // ----- INTERNAL CALLBACKS -----
    void on_registration() override;

  private:
    std::shared_ptr<OrbDBus::Proxy> path_create(const std::string& path) override;
    std::shared_ptr<OrbDBus::Interfaces::Properties> properties();
    std::shared_ptr<GattService1> gattservice1();
};

}  // namespace OrbBluez

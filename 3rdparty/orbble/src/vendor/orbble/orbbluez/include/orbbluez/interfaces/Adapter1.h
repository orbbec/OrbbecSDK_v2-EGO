#pragma once

#include <orbdbus/advanced/Interface.h>
#include <orbdbus/advanced/InterfaceRegistry.h>

#include <optional>
#include <string>
#include <vector>

namespace OrbBluez {

class Adapter1 : public OrbDBus::Interface {
  public:
    // ----- TYPES -----
    struct DiscoveryFilter {
        typedef enum { AUTO, BREDR, LE } TransportType;
        std::vector<std::string> UUIDs = {};
        std::optional<int16_t> RSSI;
        std::optional<uint16_t> Pathloss;
        TransportType Transport = TransportType::AUTO;
        bool DuplicateData = true;
        bool Discoverable = false;
        std::string Pattern = "";
    };

    // ----- CONSTRUCTORS -----
    Adapter1(std::shared_ptr<OrbDBus::Connection> conn, std::shared_ptr<OrbDBus::Proxy> proxy);
    virtual ~Adapter1();

    // ----- METHODS -----
    void RemoveDevice(std::string device_path);
    void StartDiscovery();
    void StopDiscovery();
    void SetDiscoveryFilter(DiscoveryFilter filter);
    std::string ConnectDevice(const std::string& address, const std::string& address_type);
    OrbDBus::Holder GetDiscoveryFilters();

    // ----- PROPERTIES -----
    Property<std::string>& Alias = property<std::string>("Alias");
    Property<bool>& Discovering = property<bool>("Discovering");
    Property<bool>& Powered = property<bool>("Powered");
    Property<std::string>& Address = property<std::string>("Address");

  private:
    static const OrbDBus::AutoRegisterInterface<Adapter1> registry;
};

}  // namespace OrbBluez

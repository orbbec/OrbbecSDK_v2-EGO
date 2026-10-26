#pragma once
#include <orbdbus/advanced/Interface.h>
#include <orbdbus/advanced/InterfaceRegistry.h>

#include <string>
#include <vector>

namespace OrbBluez {

class LEAdvertisingManager1 : public OrbDBus::Interface {
  public:
    // ----- TYPES -----

    // ----- CONSTRUCTORS -----

    LEAdvertisingManager1(std::shared_ptr<OrbDBus::Connection> conn, std::shared_ptr<OrbDBus::Proxy> proxy);
    virtual ~LEAdvertisingManager1();

    // ----- METHODS -----

    void RegisterAdvertisement(std::string advertisement_path);
    void UnregisterAdvertisement(std::string advertisement_path);

    // ----- PROPERTIES -----

    Property<uint8_t>& ActiveInstances = property<uint8_t>("ActiveInstances");
    Property<uint8_t>& SupportedInstances = property<uint8_t>("SupportedInstances");
    Property<std::vector<std::string>>& SupportedIncludes = property<std::vector<std::string>>("SupportedIncludes");
    Property<std::vector<std::string>>& SupportedSecondaryChannels = property<std::vector<std::string>>(
        "SupportedSecondaryChannels");

  private:
    static const OrbDBus::AutoRegisterInterface<LEAdvertisingManager1> registry;
};

}  // namespace OrbBluez

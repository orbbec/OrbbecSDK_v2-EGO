#pragma once

#include <orbdbus/advanced/Interface.h>
#include <orbdbus/advanced/InterfaceRegistry.h>

#include <string>

#include "orbbluez/Types.h"

namespace OrbBluez {

class Device1 : public OrbDBus::Interface {
  public:
    Device1(std::shared_ptr<OrbDBus::Connection> conn, std::shared_ptr<OrbDBus::Proxy> proxy);
    virtual ~Device1();

    // ----- METHODS -----
    void Connect();
    void Disconnect();
    void Pair();
    void CancelPairing();

    // ----- PROPERTIES -----
    Property<int16_t>& RSSI = property<int16_t>("RSSI");
    Property<int16_t>& TxPower = property<int16_t>("TxPower");
    Property<uint16_t>& Appearance = property<uint16_t>("Appearance");
    Property<std::string>& Address = property<std::string>("Address");
    Property<std::string>& AddressType = property<std::string>("AddressType");
    Property<std::string>& Alias = property<std::string>("Alias");
    Property<std::string>& Name = property<std::string>("Name");
    Property<std::vector<std::string>>& UUIDs = property<std::vector<std::string>>("UUIDs");
    Property<std::map<uint16_t, ByteArray>>& ManufacturerData = property<std::map<uint16_t, ByteArray>>("ManufacturerData");
    Property<std::map<std::string, ByteArray>>& ServiceData = property<std::map<std::string, ByteArray>>("ServiceData");
    Property<bool>& Paired = property<bool>("Paired");
    Property<bool>& Bonded = property<bool>("Bonded");
    Property<bool>& Trusted = property<bool>("Trusted");
    Property<std::string>& PreferredBearer = property<std::string>("PreferredBearer");
    Property<bool>& Connected = property<bool>("Connected");
    Property<bool>& ServicesResolved = property<bool>("ServicesResolved");

  private:
    static const OrbDBus::AutoRegisterInterface<Device1> registry;
};

}  // namespace OrbBluez

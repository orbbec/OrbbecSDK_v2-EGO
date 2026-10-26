#pragma once

#include <orbdbus/advanced/Interface.h>
#include <orbdbus/advanced/InterfaceRegistry.h>

#include <orbbluez/Types.h>

#include <string>

namespace OrbBluez {

class GattDescriptor1 : public OrbDBus::Interface {
  public:
    GattDescriptor1(std::shared_ptr<OrbDBus::Connection> conn, std::shared_ptr<OrbDBus::Proxy> proxy);
    virtual ~GattDescriptor1();

    // ----- METHODS -----
    void WriteValue(const ByteArray& value);
    ByteArray ReadValue();

    // ----- PROPERTIES -----
    Property<std::string>& UUID = property<std::string>("UUID");
    Property<ByteArray>& Value = property<ByteArray>("Value");

  private:
    static const OrbDBus::AutoRegisterInterface<GattDescriptor1> registry;
};

}  // namespace OrbBluez

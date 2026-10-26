#pragma once

#include <orbdbus_legacy/advanced/Proxy.h>

#include <orbbluez_legacy/Types.h>
#include <orbbluez_legacy/interfaces/GattDescriptor1.h>

#include <cstdlib>

namespace OrbBluezLegacy {

class Descriptor : public OrbDBusLegacy::Proxy {
  public:
    Descriptor(std::shared_ptr<OrbDBusLegacy::Connection> conn, const std::string& bus_name, const std::string& path);
    virtual ~Descriptor();

    // ----- METHODS -----
    ByteArray read();
    void write(ByteArray value);

    // ----- PROPERTIES -----
    std::string uuid();
    ByteArray value();

    // ----- CALLBACKS -----
    void set_on_value_changed(std::function<void(ByteArray new_value)> callback);
    void clear_on_value_changed();

  private:
    std::shared_ptr<GattDescriptor1> gattdescriptor1();
};

}  // namespace OrbBluezLegacy

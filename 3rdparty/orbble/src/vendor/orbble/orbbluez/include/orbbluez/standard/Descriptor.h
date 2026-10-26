#pragma once

#include <orbbluez/Types.h>
#include <orbbluez/interfaces/GattDescriptor1.h>
#include <orbdbus/advanced/Proxy.h>
#include <orbdbus/interfaces/Properties.h>

namespace OrbBluez {

class Descriptor : public OrbDBus::Proxy {
  public:
    Descriptor(std::shared_ptr<OrbDBus::Connection> conn, const std::string& bus_name, const std::string& path);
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

    // ----- INTERNAL CALLBACKS -----
    void on_registration() override;

  private:
    std::shared_ptr<OrbDBus::Interfaces::Properties> properties();
    std::shared_ptr<GattDescriptor1> gattdescriptor1();
};

}  // namespace OrbBluez

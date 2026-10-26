#pragma once

#include <orbdbus_legacy/advanced/Proxy.h>

#include <orbbluez_legacy/Descriptor.h>
#include <orbbluez_legacy/Types.h>
#include <orbbluez_legacy/interfaces/GattCharacteristic1.h>

#include <cstdlib>

namespace OrbBluezLegacy {

class Characteristic : public OrbDBusLegacy::Proxy {
  public:
    Characteristic(std::shared_ptr<OrbDBusLegacy::Connection> conn, const std::string& bus_name,
                   const std::string& path);
    virtual ~Characteristic();

    std::shared_ptr<Descriptor> get_descriptor(const std::string& uuid);

    // ----- METHODS -----
    ByteArray read();
    void write_request(ByteArray value);
    void write_command(ByteArray value);
    void start_notify();
    void stop_notify();

    // ----- PROPERTIES -----
    std::vector<std::shared_ptr<Descriptor>> descriptors();

    std::string uuid();
    ByteArray value();
    bool notifying();
    std::vector<std::string> flags();
    uint16_t mtu();

    // ----- CALLBACKS -----
    void set_on_value_changed(std::function<void(ByteArray new_value)> callback);
    void clear_on_value_changed();

  private:
    std::shared_ptr<OrbDBusLegacy::Proxy> path_create(const std::string& path) override;

    std::shared_ptr<GattCharacteristic1> gattcharacteristic1();
};

}  // namespace OrbBluezLegacy

#pragma once

#include <orbdbus/advanced/Proxy.h>
#include <orbbluez/standard/Device.h>
#include <orbbluez/standard/Advertisement.h>
#include <orbdbus/interfaces/Properties.h>
#include <orbbluez/interfaces/Adapter1.h>
#include <orbbluez/interfaces/GattManager1.h>
#include <orbbluez/interfaces/LEAdvertisingManager1.h>
#include <kvn/kvn_safe_callback.hpp>
#include <functional>

namespace OrbBluez {

class Adapter : public OrbDBus::Proxy {
  public:
    typedef Adapter1::DiscoveryFilter DiscoveryFilter;

    Adapter(std::shared_ptr<OrbDBus::Connection> conn, const std::string& bus_name, const std::string& path);
    virtual ~Adapter();

    std::string identifier() const;
    std::string address();
    std::string alias();
    void alias(std::string alias);
    bool discovering();
    bool powered();
    void powered(bool powered);

    void discovery_filter(const DiscoveryFilter& filter);
    void discovery_start();
    void discovery_stop();
    std::string connect_device(const std::string& address, const std::string& address_type);

    std::shared_ptr<Device> device_get(const std::string& path);
    void device_remove(const std::string& path);
    void device_remove(const std::shared_ptr<Device>& device);
    std::vector<std::shared_ptr<Device>> device_paired_get();
    std::vector<std::shared_ptr<Device>> device_bonded_get();

    void set_on_device_updated(std::function<void(std::shared_ptr<Device> device)> callback);
    void clear_on_device_updated();
    void set_on_powered_changed(std::function<void(bool powered)> callback);
    void clear_on_powered_changed();

    void register_advertisement(const std::shared_ptr<Advertisement>& advertisement);
    void unregister_advertisement(const std::shared_ptr<Advertisement>& advertisement);
    uint8_t active_advertisement_instances();
    uint8_t supported_advertisement_instances();
    std::vector<std::string> supported_secondary_channels();
    void register_application(const std::string& application_path);
    void unregister_application(const std::string& application_path);

    void on_registration() override;

  private:
    std::shared_ptr<OrbDBus::Proxy> path_create(const std::string& path) override;
    void on_child_signal_received(std::shared_ptr<OrbDBus::Proxy> child) override;
    std::shared_ptr<OrbDBus::Interfaces::Properties> properties();
    std::shared_ptr<Adapter1> adapter1();
    std::shared_ptr<GattManager1> gatt_manager1();
    std::shared_ptr<LEAdvertisingManager1> le_advertising_manager1();

    kvn::safe_callback<void(std::shared_ptr<Device> device)> _on_device_updated;
};

}  // namespace OrbBluez

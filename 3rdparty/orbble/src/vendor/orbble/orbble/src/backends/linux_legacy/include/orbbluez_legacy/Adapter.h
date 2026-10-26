#pragma once

#include <orbdbus_legacy/advanced/Proxy.h>

#include <orbbluez_legacy/Device.h>
#include <orbbluez_legacy/interfaces/Adapter1.h>

#include <kvn/kvn_safe_callback.hpp>

#include <functional>

namespace OrbBluezLegacy {

class Adapter : public OrbDBusLegacy::Proxy {
  public:
    typedef Adapter1::DiscoveryFilter DiscoveryFilter;

    Adapter(std::shared_ptr<OrbDBusLegacy::Connection> conn, const std::string& bus_name, const std::string& path);
    virtual ~Adapter();

    std::string identifier() const;
    std::string address();
    bool discovering();
    bool powered();

    void discovery_filter(const DiscoveryFilter& filter);
    void discovery_start();
    void discovery_stop();

    std::shared_ptr<Device> device_get(const std::string& path);
    void device_remove(const std::string& path);
    void device_remove(const std::shared_ptr<Device>& device);
    std::vector<std::shared_ptr<Device>> device_paired_get();

    void set_on_device_updated(std::function<void(std::shared_ptr<Device> device)> callback);
    void clear_on_device_updated();

  private:
    std::shared_ptr<OrbDBusLegacy::Proxy> path_create(const std::string& path) override;

    std::shared_ptr<Adapter1> adapter1();

    kvn::safe_callback<void(std::shared_ptr<Device> device)> _on_device_updated;
};

}  // namespace OrbBluezLegacy

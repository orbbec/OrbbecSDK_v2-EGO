#pragma once

#include <orbdbus_legacy/advanced/Proxy.h>
#include <orbdbus_legacy/interfaces/ObjectManager.h>

#include <orbbluez_legacy/BluezRoot.h>
#include <orbbluez_legacy/Adapter.h>
#include <orbbluez_legacy/Agent.h>

#include <vector>

namespace OrbBluezLegacy {

class Bluez {
  public:
    Bluez();
    virtual ~Bluez();

    // Delete copy and move operations
    Bluez(const Bluez&) = delete;
    Bluez& operator=(const Bluez&) = delete;
    Bluez(Bluez&&) = delete;
    Bluez& operator=(Bluez&&) = delete;

    void init();
    void run_async();

    std::vector<std::shared_ptr<Adapter>> get_adapters();
    std::shared_ptr<Agent> get_agent();
    void register_agent();

  private:
    std::shared_ptr<OrbDBusLegacy::Connection> _conn;
    std::shared_ptr<OrbBluezLegacy::BluezRoot> _bluez_root;
};

}  // namespace OrbBluezLegacy

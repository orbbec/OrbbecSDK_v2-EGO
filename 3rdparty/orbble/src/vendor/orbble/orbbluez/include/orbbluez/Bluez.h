#pragma once

#include <orbdbus/advanced/Proxy.h>

#include <orbbluez/standard/Adapter.h>
#include <orbbluez/standard/Agent.h>
#include <orbbluez/standard/BluezRoot.h>
#include <orbbluez/standard/CustomRoot.h>
#include <vector>

namespace OrbBluez {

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

    std::shared_ptr<CustomRoot> root_custom();
    std::shared_ptr<BluezRoot> root_bluez();

    std::vector<std::shared_ptr<Adapter>> get_adapters();
    void register_agent(std::shared_ptr<Agent> agent);

  private:
    std::shared_ptr<OrbDBus::Connection> _conn;
    std::shared_ptr<OrbBluez::BluezRoot> _bluez_root;
    std::shared_ptr<OrbBluez::CustomRoot> _custom_root;
};

}  // namespace OrbBluez

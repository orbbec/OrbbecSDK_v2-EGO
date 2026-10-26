#include <orbbluez_legacy/BluezOrg.h>
#include <orbbluez_legacy/BluezOrgBluez.h>

using namespace OrbBluezLegacy;

BluezOrg::BluezOrg(std::shared_ptr<OrbDBusLegacy::Connection> conn, const std::string& bus_name, const std::string& path)
    : Proxy(conn, bus_name, path) {}

std::vector<std::shared_ptr<Adapter>> BluezOrg::get_adapters() {
    return std::dynamic_pointer_cast<BluezOrgBluez>(path_get("/org/bluez"))->get_adapters();
}

void BluezOrg::register_agent(std::shared_ptr<Agent> agent) {
    std::dynamic_pointer_cast<BluezOrgBluez>(path_get("/org/bluez"))->register_agent(agent);
}

std::shared_ptr<OrbDBusLegacy::Proxy> BluezOrg::path_create(const std::string& path) {
    auto child = std::make_shared<BluezOrgBluez>(_conn, _bus_name, path);
    return std::static_pointer_cast<OrbDBusLegacy::Proxy>(child);
}
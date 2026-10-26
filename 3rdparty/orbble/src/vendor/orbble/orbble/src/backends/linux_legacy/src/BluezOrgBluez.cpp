#include <orbbluez_legacy/Adapter.h>
#include <orbbluez_legacy/BluezOrgBluez.h>

#include <cctype>

using namespace OrbBluezLegacy;

namespace {

bool is_bluez_adapter_path(const std::string& path) {
    const std::size_t start = path.find_last_of('/');
    const std::string name = start == std::string::npos ? path : path.substr(start + 1);

    if (name.size() <= 3 || name.compare(0, 3, "hci") != 0) {
        return false;
    }

    for (std::size_t i = 3; i < name.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(name[i]))) {
            return false;
        }
    }

    return true;
}

}  // namespace

BluezOrgBluez::BluezOrgBluez(std::shared_ptr<OrbDBusLegacy::Connection> conn, const std::string& bus_name,
                             const std::string& path)
    : Proxy(conn, bus_name, path) {}

std::shared_ptr<OrbDBusLegacy::Proxy> BluezOrgBluez::path_create(const std::string& path) {
    if (!is_bluez_adapter_path(path)) {
        return OrbDBusLegacy::Proxy::path_create(path);
    }

    auto child = std::make_shared<Adapter>(_conn, _bus_name, path);
    return std::static_pointer_cast<OrbDBusLegacy::Proxy>(child);
}

std::shared_ptr<AgentManager1> BluezOrgBluez::agentmanager1() {
    return std::dynamic_pointer_cast<AgentManager1>(interface_get("org.bluez.AgentManager1"));
}

void BluezOrgBluez::register_agent(std::shared_ptr<Agent> agent) {
    agentmanager1()->RegisterAgent(agent->path(), agent->capabilities());
}

std::vector<std::shared_ptr<Adapter>> BluezOrgBluez::get_adapters() {
    std::vector<std::shared_ptr<Adapter>> adapters;
    for (auto& adapter : children_casted<Adapter>()) {
        if (adapter && adapter->valid() && is_bluez_adapter_path(adapter->path())) {
            adapters.push_back(adapter);
        }
    }
    return adapters;
}

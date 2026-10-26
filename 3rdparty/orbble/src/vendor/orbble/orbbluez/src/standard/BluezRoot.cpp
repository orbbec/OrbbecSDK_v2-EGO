#include <orbbluez/standard/BluezOrg.h>
#include <orbbluez/standard/BluezRoot.h>
#include <orbdbus/interfaces/ObjectManager.h>

using namespace OrbBluez;

BluezRoot::BluezRoot(std::shared_ptr<OrbDBus::Connection> conn, const std::string& bus_name, const std::string& path)
    : Proxy(conn, bus_name, path) {}

void BluezRoot::on_registration() {
    _interfaces.emplace(
        std::make_pair("org.freedesktop.DBus.ObjectManager",
                       std::make_shared<OrbDBus::Interfaces::ObjectManager>(_conn, shared_from_this())));
}

void BluezRoot::load_managed_objects() {
    OrbDBus::Holder managed_objects = object_manager()->GetManagedObjects();
    for (auto& [path, managed_interfaces] :
         managed_objects.get<std::map<OrbDBus::ObjectPath, OrbDBus::Holder>>()) {
        path_add(path, managed_interfaces);
    }
}

std::vector<std::shared_ptr<Adapter>> BluezRoot::get_adapters() {
    return std::dynamic_pointer_cast<BluezOrg>(path_get("/org"))->get_adapters();
}

void BluezRoot::register_agent(std::shared_ptr<Agent> agent) {
    std::dynamic_pointer_cast<BluezOrg>(path_get("/org"))->register_agent(agent);
}

std::shared_ptr<OrbDBus::Proxy> BluezRoot::path_create(const std::string& path) {
    auto child = std::make_shared<BluezOrg>(_conn, _bus_name, path);
    return std::static_pointer_cast<OrbDBus::Proxy>(child);
}

std::shared_ptr<OrbDBus::Interfaces::ObjectManager> BluezRoot::object_manager() {
    return std::dynamic_pointer_cast<OrbDBus::Interfaces::ObjectManager>(
        interface_get("org.freedesktop.DBus.ObjectManager"));
}

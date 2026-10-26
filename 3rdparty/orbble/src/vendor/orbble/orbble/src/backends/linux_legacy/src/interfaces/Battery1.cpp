#include "orbbluez_legacy/interfaces/Battery1.h"

#include <iostream>

using namespace OrbBluezLegacy;

const OrbDBusLegacy::AutoRegisterInterface<Battery1> Battery1::registry{
    "org.bluez.Battery1",
    // clang-format off
    [](std::shared_ptr<OrbDBusLegacy::Connection> conn, const std::string& bus_name, const std::string& path, const OrbDBusLegacy::Holder& options) -> std::shared_ptr<OrbDBusLegacy::Interface> {
        return std::static_pointer_cast<OrbDBusLegacy::Interface>(std::make_shared<Battery1>(conn, path));
    }
    // clang-format on
};

Battery1::Battery1(std::shared_ptr<OrbDBusLegacy::Connection> conn, std::string path)
    : OrbDBusLegacy::Interface(conn, "org.bluez", path, "org.bluez.Battery1") {}

Battery1::~Battery1() { OnPercentageChanged.unload(); }

uint8_t Battery1::Percentage() {
    std::scoped_lock lock(_property_update_mutex);
    return _properties["Percentage"].get_byte();
}

void Battery1::property_changed(std::string option_name) {
    if (option_name == "Percentage") {
        OnPercentageChanged();
    }
}

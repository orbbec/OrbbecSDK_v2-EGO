#include "orbbluez/interfaces/GattService1.h"

using namespace OrbBluez;

const OrbDBus::AutoRegisterInterface<GattService1> GattService1::registry{
    "org.bluez.GattService1",
    // clang-format off
    [](std::shared_ptr<OrbDBus::Connection> conn, std::shared_ptr<OrbDBus::Proxy> proxy) -> std::shared_ptr<OrbDBus::Interface> {
        return std::static_pointer_cast<OrbDBus::Interface>(std::make_shared<GattService1>(conn, proxy));
    }
    // clang-format on
};

GattService1::GattService1(std::shared_ptr<OrbDBus::Connection> conn, std::shared_ptr<OrbDBus::Proxy> proxy)
    : OrbDBus::Interface(conn, proxy, "org.bluez.GattService1") {}

// IMPORTANT: The destructor is defined here (instead of inline) to anchor the vtable to this object file.
// This prevents the linker from stripping this translation unit and ensures the static 'registry' variable is
// initialized at startup.
GattService1::~GattService1() = default;

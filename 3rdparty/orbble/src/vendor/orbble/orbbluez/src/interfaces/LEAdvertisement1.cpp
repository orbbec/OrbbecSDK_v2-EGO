#include "orbbluez/interfaces/LEAdvertisement1.h"

using namespace OrbBluez;

const OrbDBus::AutoRegisterInterface<LEAdvertisement1> LEAdvertisement1::registry{
    "org.bluez.LEAdvertisement1",
    // clang-format off
    [](std::shared_ptr<OrbDBus::Connection> conn, std::shared_ptr<OrbDBus::Proxy> proxy) -> std::shared_ptr<OrbDBus::Interface> {
        return std::static_pointer_cast<OrbDBus::Interface>(std::make_shared<LEAdvertisement1>(conn, proxy));
    }
    // clang-format on
};

LEAdvertisement1::LEAdvertisement1(std::shared_ptr<OrbDBus::Connection> conn, std::shared_ptr<OrbDBus::Proxy> proxy)
    : OrbDBus::Interface(conn, proxy, "org.bluez.LEAdvertisement1") {
}

// IMPORTANT: The destructor is defined here (instead of inline) to anchor the vtable to this object file.
// This prevents the linker from stripping this translation unit and ensures the static 'registry' variable is
// initialized at startup.
LEAdvertisement1::~LEAdvertisement1() = default;

void LEAdvertisement1::message_handle(OrbDBus::Message& msg) {
    if (msg.is_method_call(_interface_name, "Release")) {
        OnRelease();

        OrbDBus::Message reply = OrbDBus::Message::create_method_return(msg);
        _conn->send(reply);

    }
}
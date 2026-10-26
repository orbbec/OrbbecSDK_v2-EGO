#include "orbbluez/interfaces/GattDescriptor1.h"

using namespace OrbBluez;

const OrbDBus::AutoRegisterInterface<GattDescriptor1> GattDescriptor1::registry{
    "org.bluez.GattDescriptor1",
    // clang-format off
    [](std::shared_ptr<OrbDBus::Connection> conn, std::shared_ptr<OrbDBus::Proxy> proxy) -> std::shared_ptr<OrbDBus::Interface> {
        return std::static_pointer_cast<OrbDBus::Interface>(std::make_shared<GattDescriptor1>(conn, proxy));
    }
    // clang-format on
};

GattDescriptor1::GattDescriptor1(std::shared_ptr<OrbDBus::Connection> conn, std::shared_ptr<OrbDBus::Proxy> proxy)
    : OrbDBus::Interface(conn, proxy, "org.bluez.GattDescriptor1") {}

// IMPORTANT: The destructor is defined here (instead of inline) to anchor the vtable to this object file.
// This prevents the linker from stripping this translation unit and ensures the static 'registry' variable is
// initialized at startup.
GattDescriptor1::~GattDescriptor1() = default;

void GattDescriptor1::WriteValue(const ByteArray& value) {
    OrbDBus::Holder value_data = OrbDBus::Holder::create<std::vector<OrbDBus::Holder>>();
    for (size_t i = 0; i < value.size(); i++) {
        value_data.array_append(OrbDBus::Holder::create<uint8_t>(value[i]));
    }

    OrbDBus::Holder options = OrbDBus::Holder::create<std::map<std::string, OrbDBus::Holder>>();

    auto msg = create_method_call("WriteValue");
    msg.append_argument(value_data, "ay");
    msg.append_argument(options, "a{sv}");
    _conn->send_with_reply(msg);
}

ByteArray GattDescriptor1::ReadValue() {
    auto msg = create_method_call("ReadValue");

    // NOTE: ReadValue requires an additional argument, which currently is not supported
    OrbDBus::Holder options = OrbDBus::Holder::create<std::map<std::string, OrbDBus::Holder>>();
    msg.append_argument(options, "a{sv}");

    OrbDBus::Message reply_msg = _conn->send_with_reply(msg);
    OrbDBus::Holder value = reply_msg.extract();
    Value.set(value);

    return Value();
}

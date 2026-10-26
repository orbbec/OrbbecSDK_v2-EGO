#include "orbbluez/interfaces/Adapter1.h"

using namespace OrbBluez;

const OrbDBus::AutoRegisterInterface<Adapter1> Adapter1::registry{
    "org.bluez.Adapter1",
    // clang-format off
    [](std::shared_ptr<OrbDBus::Connection> conn, std::shared_ptr<OrbDBus::Proxy> proxy) -> std::shared_ptr<OrbDBus::Interface> {
        return std::static_pointer_cast<OrbDBus::Interface>(std::make_shared<Adapter1>(conn, proxy));
    }
    // clang-format on
};

Adapter1::Adapter1(std::shared_ptr<OrbDBus::Connection> conn, std::shared_ptr<OrbDBus::Proxy> proxy)
    : OrbDBus::Interface(conn, proxy, "org.bluez.Adapter1") {}

// IMPORTANT: The destructor is defined here (instead of inline) to anchor the vtable to this object file.
// This prevents the linker from stripping this translation unit and ensures the static 'registry' variable is
// initialized at startup.
Adapter1::~Adapter1() = default;

void Adapter1::StartDiscovery() {
    auto msg = create_method_call("StartDiscovery");
    _conn->send_with_reply(msg);
}

void Adapter1::StopDiscovery() {
    auto msg = create_method_call("StopDiscovery");
    _conn->send_with_reply(msg);
    // NOTE: It might take a few seconds until the peripheral reports that is has actually stopped discovering.
}

OrbDBus::Holder Adapter1::GetDiscoveryFilters() {
    auto msg = create_method_call("GetDiscoveryFilters");
    OrbDBus::Message reply_msg = _conn->send_with_reply(msg);
    OrbDBus::Holder discovery_filters = reply_msg.extract();
    return discovery_filters;
}

void Adapter1::SetDiscoveryFilter(DiscoveryFilter filter) {
    OrbDBus::Holder properties = OrbDBus::Holder::create<std::map<std::string, OrbDBus::Holder>>();

    if (filter.UUIDs.size() > 0) {
        OrbDBus::Holder uuids = OrbDBus::Holder::create<std::vector<OrbDBus::Holder>>();
        for (size_t i = 0; i < filter.UUIDs.size(); i++) {
            uuids.array_append(OrbDBus::Holder::create<std::string>(filter.UUIDs.at(i)));
        }
        properties.dict_append(OrbDBus::Holder::Type::ARRAY, "UUIDs", uuids);
    }

    if (filter.RSSI.has_value()) {
        properties.dict_append(OrbDBus::Holder::Type::INT16, "RSSI",
                               OrbDBus::Holder::create<int16_t>(filter.RSSI.value()));
    }

    if (filter.Pathloss.has_value()) {
        properties.dict_append(OrbDBus::Holder::Type::UINT16, "Pathloss",
                               OrbDBus::Holder::create<uint16_t>(filter.Pathloss.value()));
    }

    switch (filter.Transport) {
        case DiscoveryFilter::TransportType::AUTO: {
            properties.dict_append(OrbDBus::Holder::Type::STRING, "Transport",
                                   OrbDBus::Holder::create<std::string>("auto"));
            break;
        }
        case DiscoveryFilter::TransportType::BREDR: {
            properties.dict_append(OrbDBus::Holder::Type::STRING, "Transport",
                                   OrbDBus::Holder::create<std::string>("bredr"));
            break;
        }
        case DiscoveryFilter::TransportType::LE: {
            properties.dict_append(OrbDBus::Holder::Type::STRING, "Transport",
                                   OrbDBus::Holder::create<std::string>("le"));
            break;
        }
    }

    if (!filter.DuplicateData) {
        properties.dict_append(OrbDBus::Holder::Type::BOOLEAN, "DuplicateData",
                               OrbDBus::Holder::create<bool>(false));
    }

    if (filter.Discoverable) {
        properties.dict_append(OrbDBus::Holder::Type::BOOLEAN, "Discoverable",
                               OrbDBus::Holder::create<bool>(false));
    }

    if (filter.Pattern.size() > 0) {
        properties.dict_append(OrbDBus::Holder::Type::STRING, "Pattern",
                               OrbDBus::Holder::create<std::string>(filter.Pattern));
    }

    auto msg = create_method_call("SetDiscoveryFilter");
    msg.append_argument(properties, "a{sv}");
    _conn->send_with_reply(msg);
}

std::string Adapter1::ConnectDevice(const std::string& address, const std::string& address_type) {
    OrbDBus::Holder properties = OrbDBus::Holder::create<std::map<std::string, OrbDBus::Holder>>();
    properties.dict_append(OrbDBus::Holder::Type::STRING, "Address",
                           OrbDBus::Holder::create<std::string>(address));
    properties.dict_append(OrbDBus::Holder::Type::STRING, "AddressType",
                           OrbDBus::Holder::create<std::string>(address_type));

    auto msg = create_method_call("ConnectDevice");
    msg.append_argument(properties, "a{sv}");
    OrbDBus::Message reply_msg = _conn->send_with_reply(msg);
    return static_cast<std::string>(reply_msg.extract().get<OrbDBus::ObjectPath>());
}

void Adapter1::RemoveDevice(std::string device_path) {
    auto msg = create_method_call("RemoveDevice");
    msg.append_argument(OrbDBus::Holder::create<OrbDBus::ObjectPath>(device_path), "o");
    _conn->send_with_reply(msg);
}

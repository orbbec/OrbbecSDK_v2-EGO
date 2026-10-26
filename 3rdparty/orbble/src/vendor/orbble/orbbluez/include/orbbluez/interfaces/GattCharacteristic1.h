#pragma once

#include <orbdbus/advanced/Interface.h>
#include <orbdbus/advanced/InterfaceRegistry.h>
#include <orbdbus/base/UnixSocket.h>

#include <orbbluez/Types.h>

#include <memory>
#include <optional>
#include <string>

namespace OrbBluez {

class GattCharacteristic1 : public OrbDBus::Interface {
  public:
    typedef enum { REQUEST = 0, COMMAND } WriteType;

    struct ValueOptions {
        std::optional<OrbDBus::ObjectPath> device;
        std::optional<uint16_t> mtu;
        std::optional<uint16_t> offset;
        std::optional<std::string> type;
        std::optional<std::string> link;
        std::optional<bool> prepare_authorize;
    };

    GattCharacteristic1(std::shared_ptr<OrbDBus::Connection> conn, std::shared_ptr<OrbDBus::Proxy> proxy);
    virtual ~GattCharacteristic1();

    // ----- METHODS -----
    void StartNotify();
    void StopNotify();
    void WriteValue(const ByteArray& value, WriteType type);
    ByteArray ReadValue();

    // ----- PROPERTIES -----
    Property<std::string>& UUID = property<std::string>("UUID");
    Property<OrbDBus::ObjectPath>& Service = property<OrbDBus::ObjectPath>("Service");
    Property<ByteArray>& Value = property<ByteArray>("Value");
    Property<bool>& Notifying = property<bool>("Notifying");
    Property<bool>& NotifyAcquired = property<bool>("NotifyAcquired");
    Property<std::vector<std::string>>& Flags = property<std::vector<std::string>>("Flags", {"read", "write", "notify"});
    // For local GATT server objects, this property is not a per-device negotiated MTU.
    // Use ValueOptions::mtu from server-side ReadValue/WriteValue callbacks instead.
    Property<uint16_t>& MTU = property<uint16_t>("MTU");

    // ----- CALLBACKS -----
    kvn::safe_callback<void()> OnValueChanged;
    kvn::safe_callback<void(ByteArray value, ValueOptions options)> OnWriteValue;
    kvn::safe_callback<void(ValueOptions options)> OnReadValue;
    kvn::safe_callback<void()> OnStartNotify;
    kvn::safe_callback<void()> OnStopNotify;
    // The socket is the application-owned endpoint of the acquired notify stream.
    kvn::safe_callback<void(OrbDBus::UnixSocket socket, ValueOptions options)> OnAcquireNotify;

    // ------ SPECIAL METHODS ------
    void enable_acquire_notify();
    void disable_acquire_notify();

    void message_handle(OrbDBus::Message& msg) override;

  private:
    ValueOptions _parse_value_options(const OrbDBus::Holder& options);

    static const OrbDBus::AutoRegisterInterface<GattCharacteristic1> registry;
};

}  // namespace OrbBluez

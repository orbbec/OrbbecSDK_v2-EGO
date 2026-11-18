#pragma once

// Language level: C++11. Thin libdbus-1 wrapper for the BlueZ system bus.
//
// The signal pump owns one long-lived private connection, and synchronous
// method calls own another. The call connection must outlive each individual
// reply: BlueZ binds discovery ownership to the calling D-Bus connection, so a
// connection closed right after StartDiscovery makes BlueZ stop scanning again.
// Calls are serialised by mutex_ because libdbus is not thread-safe per
// connection and the pump must never serve a blocking reply.

#include "platform/BleError.h"

#include <dbus/dbus.h>

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>

namespace omnible { namespace ble { namespace linux_bluez {

// Builds a method call. The caller owns the returned message and must unref it.
DBusMessage* NewMethodCall(const std::string& destination, const std::string& path,
                           const std::string& interface, const std::string& method);

// Appends one argument to a message that was just created by NewMethodCall.
void AppendStringArg(DBusMessage* message, const std::string& value);
// Appends a{sv} holding exactly one string entry, as used by SetDiscoveryFilter.
void AppendStringVariantDictArg(DBusMessage* message, const std::string& key, const std::string& value);
// Appends one boolean variant, as used by org.bluez.Adapter1.Powered.
void AppendBoolVariantArg(DBusMessage* message, bool value);

class BluezBus {
public:
    BluezBus();
    ~BluezBus();

    BluezBus(const BluezBus&) = delete;
    BluezBus& operator=(const BluezBus&) = delete;

    // Registers a match rule on the signal connection.
    void AddSignalMatch(const std::string& rule, int timeout_ms);

    // Sends `request` on the call connection and waits for the reply.
    // Returns false for a well-formed D-Bus error. Does not take ownership.
    bool TryCall(DBusMessage* request, DBusMessage** reply, std::string* error_name,
                 std::string* error_message, int timeout_ms);

    // Same, but throws BleError with the mapped BlueZ error code.
    void Call(DBusMessage* request, DBusMessage** reply, int timeout_ms);

    // The sink runs on the pump thread. It must not make blocking D-Bus calls.
    void SetSignalSink(std::function<void(DBusMessage*)> sink);

    // Signal pump. Only one thread may call these.
    void DispatchOnce(int timeout_ms);
    void DispatchPending();

    DBusConnection* signal_connection() const noexcept { return signal_; }

private:
    DBusConnection* signal_;
    DBusConnection* call_;
    std::mutex call_mutex_;
    std::function<void(DBusMessage*)> sink_;
};

} } }  // namespace omnible::ble::linux_bluez

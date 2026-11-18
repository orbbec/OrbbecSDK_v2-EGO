#include "platform/linux/BluezBus.h"

#include "platform/linux/LinuxSupport.h"

#include <cstring>

namespace omnible { namespace ble { namespace linux_bluez {
namespace {

DBusConnection* OpenSystemBus(const char* role) {
    DBusError error;
    dbus_error_init(&error);
    DBusConnection* connection = dbus_bus_get_private(DBUS_BUS_SYSTEM, &error);
    if (connection == nullptr) {
        const std::string message = error.message != nullptr ? error.message : "unknown error";
        dbus_error_free(&error);
        throw BleError(ErrorCode::BluetoothUnavailable,
                       std::string("Cannot open the BlueZ system bus for ") + role + ": " + message);
    }
    dbus_connection_set_exit_on_disconnect(connection, FALSE);
    return connection;
}

void AppendString(DBusMessageIter* iter, const std::string& value) {
    const char* text = value.c_str();
    if (!dbus_message_iter_append_basic(iter, DBUS_TYPE_STRING, &text)) {
        throw BleError(ErrorCode::OperationFailed, "Cannot append a D-Bus string.");
    }
}

}  // namespace

DBusMessage* NewMethodCall(const std::string& destination, const std::string& path,
                           const std::string& interface, const std::string& method) {
    DBusMessage* message = dbus_message_new_method_call(
        destination.c_str(), path.c_str(), interface.c_str(), method.c_str());
    if (message == nullptr) {
        throw BleError(ErrorCode::OperationFailed, "Cannot allocate a D-Bus method call.");
    }
    return message;
}

void AppendStringArg(DBusMessage* message, const std::string& value) {
    if (message == nullptr) throw BleError(ErrorCode::InvalidArgument, "D-Bus message is null.");
    DBusMessageIter iter;
    dbus_message_iter_init_append(message, &iter);
    AppendString(&iter, value);
}

void AppendStringVariantDictArg(DBusMessage* message, const std::string& key,
                                const std::string& value) {
    if (message == nullptr) throw BleError(ErrorCode::InvalidArgument, "D-Bus message is null.");
    DBusMessageIter root;
    DBusMessageIter dict;
    DBusMessageIter entry;
    DBusMessageIter variant;
    dbus_message_iter_init_append(message, &root);
    if (!dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "{sv}", &dict)) {
        throw BleError(ErrorCode::OperationFailed, "Cannot open a D-Bus dictionary.");
    }
    if (!dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry)) {
        throw BleError(ErrorCode::OperationFailed, "Cannot open a D-Bus dictionary entry.");
    }
    AppendString(&entry, key);
    if (!dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &variant)) {
        throw BleError(ErrorCode::OperationFailed, "Cannot open a D-Bus variant.");
    }
    AppendString(&variant, value);
    if (!dbus_message_iter_close_container(&entry, &variant) ||
        !dbus_message_iter_close_container(&dict, &entry) ||
        !dbus_message_iter_close_container(&root, &dict)) {
        throw BleError(ErrorCode::OperationFailed, "Cannot close a D-Bus dictionary.");
    }
}

void AppendBoolVariantArg(DBusMessage* message, bool value) {
    if (message == nullptr) throw BleError(ErrorCode::InvalidArgument, "D-Bus message is null.");
    DBusMessageIter root;
    DBusMessageIter variant;
    dbus_bool_t raw = value ? TRUE : FALSE;
    dbus_message_iter_init_append(message, &root);
    if (!dbus_message_iter_open_container(&root, DBUS_TYPE_VARIANT, "b", &variant)) {
        throw BleError(ErrorCode::OperationFailed, "Cannot open a D-Bus boolean variant.");
    }
    if (!dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &raw) ||
        !dbus_message_iter_close_container(&root, &variant)) {
        throw BleError(ErrorCode::OperationFailed, "Cannot append a D-Bus boolean variant.");
    }
}

BluezBus::BluezBus() : signal_(nullptr), call_(nullptr) {
    signal_ = OpenSystemBus("signals");
    call_ = OpenSystemBus("method calls");
}

BluezBus::~BluezBus() {
    if (call_ != nullptr) {
        dbus_connection_close(call_);
        dbus_connection_unref(call_);
        call_ = nullptr;
    }
    if (signal_ != nullptr) {
        dbus_connection_close(signal_);
        dbus_connection_unref(signal_);
        signal_ = nullptr;
    }
}

void BluezBus::AddSignalMatch(const std::string& rule, int timeout_ms) {
    (void)timeout_ms;
    if (signal_ == nullptr) {
        throw BleError(ErrorCode::BluetoothUnavailable, "D-Bus signal connection is closed.");
    }
    // A match rule only affects the connection it is added to. Registering it
    // through Call() would put it on the method-call connection, leaving the
    // signal pump subscribed to nothing and every scan silently empty.
    DBusError error;
    dbus_error_init(&error);
    dbus_bus_add_match(signal_, rule.c_str(), &error);
    if (dbus_error_is_set(&error)) {
        const std::string name = error.name != nullptr ? error.name : "org.freedesktop.DBus.Error.Failed";
        const std::string message = error.message != nullptr ? error.message : "AddMatch failed.";
        dbus_error_free(&error);
        throw BleError(linux_support::MapBluezErrorName(name), message, name);
    }
}

bool BluezBus::TryCall(DBusMessage* request, DBusMessage** reply, std::string* error_name,
                       std::string* error_message, int timeout_ms) {
    if (request == nullptr) throw BleError(ErrorCode::InvalidArgument, "D-Bus request is null.");
    if (reply != nullptr) *reply = nullptr;
    std::lock_guard<std::mutex> lock(call_mutex_);
    DBusMessage* result = nullptr;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (call_ == nullptr) {
            try {
                call_ = OpenSystemBus("method calls");
            } catch (const BleError&) {
                call_ = nullptr;
            }
        }
        if (call_ == nullptr) {
            if (error_name != nullptr) *error_name = "org.freedesktop.DBus.Error.Disconnected";
            if (error_message != nullptr) *error_message = "D-Bus call connection is closed.";
            return false;
        }
        DBusError error;
        dbus_error_init(&error);
        result = dbus_connection_send_with_reply_and_block(call_, request, timeout_ms, &error);
        if (result != nullptr) break;
        const std::string name = error.name != nullptr ? error.name : "org.freedesktop.DBus.Error.NoReply";
        const std::string message = error.message != nullptr ? error.message : "No D-Bus reply.";
        dbus_error_free(&error);
        const bool retry = attempt == 0 && name == "org.freedesktop.DBus.Error.Disconnected";
        if (retry) {
            // The system bus restarted; reopen once and replay the request.
            dbus_connection_close(call_);
            dbus_connection_unref(call_);
            call_ = nullptr;
            continue;
        }
        if (error_name != nullptr) *error_name = name;
        if (error_message != nullptr) *error_message = message;
        return false;
    }
    if (result == nullptr) {
        if (error_name != nullptr) *error_name = "org.freedesktop.DBus.Error.NoReply";
        if (error_message != nullptr) *error_message = "No D-Bus reply.";
        return false;
    }
    if (dbus_message_get_type(result) == DBUS_MESSAGE_TYPE_ERROR) {
        const char* name = dbus_message_get_error_name(result);
        if (error_name != nullptr) *error_name = name != nullptr ? name : std::string();
        if (error_message != nullptr) *error_message = std::string(name != nullptr ? name : "D-Bus error");
        dbus_message_unref(result);
        return false;
    }
    if (reply != nullptr) *reply = result;
    else dbus_message_unref(result);
    return true;
}

void BluezBus::Call(DBusMessage* request, DBusMessage** reply, int timeout_ms) {
    std::string name;
    std::string message;
    if (TryCall(request, reply, &name, &message, timeout_ms)) return;
    throw BleError(linux_support::MapBluezErrorName(name),
                   message.empty() ? std::string("BlueZ D-Bus call failed.") : message, name);
}

void BluezBus::SetSignalSink(std::function<void(DBusMessage*)> sink) { sink_ = std::move(sink); }

void BluezBus::DispatchOnce(int timeout_ms) {
    if (signal_ == nullptr) return;
    if (!dbus_connection_read_write(signal_, timeout_ms)) return;
    while (DBusMessage* message = dbus_connection_pop_message(signal_)) {
        if (dbus_message_get_type(message) == DBUS_MESSAGE_TYPE_SIGNAL && sink_) {
            try {
                sink_(message);
            } catch (...) {
            }
        }
        dbus_message_unref(message);
    }
}

void BluezBus::DispatchPending() { DispatchOnce(0); }

} } }  // namespace omnible::ble::linux_bluez

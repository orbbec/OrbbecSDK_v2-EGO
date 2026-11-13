#include "platform/linux/LinuxBackendInternal.h"

#include "platform/CallbackGate.h"
#include "platform/linux/AttChannel.h"
#include "platform/linux/BluezBus.h"
#include "platform/linux/BluezMessages.h"
#include "platform/linux/LinuxSupport.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace orb { namespace ble {
namespace {

using namespace orb::ble::linux_bluez;

const char kBluezService[] = "org.bluez";
const char kDeviceInterface[] = "org.bluez.Device1";
const char kPropertiesInterface[] = "org.freedesktop.DBus.Properties";
const int kCallTimeoutMs = 5000;

// A controller can reject one LE connect attempt and accept the very next one
// for the same address, so a single failure is not evidence that the peer is
// unreachable. Retrying here keeps that transient out of the batch retry path,
// which pays a 1.5 s rescan plus a 1 s backoff for every failure that escapes.
const int kAttConnectAttempts = 2;
const int kAttConnectRetryDelayMs = 150;
// The retry absorbs a transient rejection and tries the other address type, and
// both of those resolve in well under a second on a peer that is there at all.
// Giving it the first attempt's full budget instead would let one attempt cost
// two of them, so a device that is simply gone would stall the batch longer than
// the outer retry it was meant to relieve.
const int kAttConnectRetryTimeoutMs = 8000;
const int kAttConnectTimeoutMs = 30000;

// The type a scan reported is a hint, not a guarantee. The first pass offers
// only that type; the last pass also offers the other one, so a wrong hint
// cannot cost the caller a full rescan-and-backoff cycle.
std::vector<AttAddressType> AttCandidates(AddressType type, bool include_fallback) {
    std::vector<AttAddressType> candidates;
    if (type == AddressType::Public) {
        candidates.push_back(AttAddressType::Public);
        if (include_fallback) candidates.push_back(AttAddressType::Random);
    } else if (type == AddressType::Random) {
        candidates.push_back(AttAddressType::Random);
        if (include_fallback) candidates.push_back(AttAddressType::Public);
    } else {
        candidates.push_back(AttAddressType::Public);
        candidates.push_back(AttAddressType::Random);
    }
    return candidates;
}

class BluezLink {
public:
    explicit BluezLink(std::string device_path) : device_path_(std::move(device_path)) {}

    // The D-Bus control connection is created lazily so a scan snapshot or a
    // disconnected peripheral does not hold two private system-bus sockets.
    BluezBus& Bus() {
        if (!bus_) bus_.reset(new BluezBus());
        return *bus_;
    }

    bool Connect(const OperationContext& context, std::string* error) {
        if (device_path_.empty()) {
            if (error != nullptr) *error = "BlueZ device path is unavailable.";
            return false;
        }
        try {
            DBusMessage* message = NewMethodCall(kBluezService, device_path_, kDeviceInterface, "Connect");
            DBusMessage* reply = nullptr;
            const int timeout = context.BoundedWaitMs(std::chrono::milliseconds(30000));
            try {
                Bus().Call(message, &reply, timeout);
            } catch (...) {
                dbus_message_unref(message);
                if (reply != nullptr) dbus_message_unref(reply);
                throw;
            }
            dbus_message_unref(message);
            if (reply != nullptr) dbus_message_unref(reply);
            return true;
        } catch (const BleError& failure) {
            if (error != nullptr) *error = failure.what();
            return false;
        }
    }

    void Disconnect() noexcept {
        if (!bus_ || device_path_.empty()) return;
        try {
            DBusMessage* message = NewMethodCall(kBluezService, device_path_, kDeviceInterface, "Disconnect");
            DBusMessage* reply = nullptr;
            bus_->Call(message, &reply, kCallTimeoutMs);
            dbus_message_unref(message);
            if (reply != nullptr) dbus_message_unref(reply);
        } catch (...) {
        }
    }

    bool IsConnected() {
        if (!bus_ || device_path_.empty()) return false;
        try {
            DBusMessage* message = NewMethodCall(kBluezService, device_path_, kPropertiesInterface, "Get");
            AppendStringArg(message, kDeviceInterface);
            AppendStringArg(message, "Connected");
            DBusMessage* reply = nullptr;
            const bool ok = bus_->TryCall(message, &reply, nullptr, nullptr, kCallTimeoutMs);
            dbus_message_unref(message);
            if (!ok || reply == nullptr) return false;
            BluezPropertyMap properties;
            const bool decoded = DecodeVariantProperty(reply, "Connected", &properties);
            dbus_message_unref(reply);
            return decoded && properties.has_connected && properties.connected;
        } catch (...) {
            return false;
        }
    }

private:
    std::unique_ptr<BluezBus> bus_;
    std::string device_path_;
};

class LinuxPeripheral final : public IBlePeripheral {
public:
    LinuxPeripheral(DeviceInfo info, std::string device_path)
        : info_(std::move(info)), device_path_(std::move(device_path)), link_(device_path_),
          att_(new AttChannel()) {}

    ~LinuxPeripheral() override { try { Disconnect(); } catch (...) {} }

    DeviceInfo Info() const override { return info_; }

    void Connect(const OperationContext& context) override {
        context.Check();
        DisconnectNoThrow();

        // The healthy path never reaches the catch, so a link that comes up on
        // the first try pays nothing for the retry.
        std::string last_error;
        for (int attempt = 0; attempt < kAttConnectAttempts; ++attempt) {
            const bool final_attempt = attempt + 1 >= kAttConnectAttempts;
            const int attempt_timeout =
                attempt == 0 ? kAttConnectTimeoutMs : kAttConnectRetryTimeoutMs;
            try {
                att_->Connect(info_.address, AttCandidates(info_.address_type, final_attempt),
                              context.BoundedWaitMs(std::chrono::milliseconds(attempt_timeout)));
                return;
            } catch (const std::exception& att_error) {
                last_error = att_error.what();
                if (final_attempt || context.IsExpired()) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(kAttConnectRetryDelayMs));
            }
        }
        throw BleError(ErrorCode::NotConnected,
                       std::string("Linux BLE connect failed. ATT: ") + last_error);
    }

    void Disconnect() override {
        std::vector<std::shared_ptr<CallbackGate> > gates;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (std::map<std::string, std::shared_ptr<CallbackGate> >::const_iterator it =
                     subscriptions_.begin();
                 it != subscriptions_.end(); ++it) {
                gates.push_back(it->second);
            }
            subscriptions_.clear();
        }
        // Drain user callbacks before tearing down the ATT socket. Otherwise a
        // callback can run after Disconnect() returned and the caller has freed
        // the state it captures.
        for (std::size_t index = 0; index < gates.size(); ++index) {
            if (gates[index]) gates[index]->Close();
        }
        att_->Disconnect();
        link_.Disconnect();
    }

    bool IsConnected() const override {
        return att_->IsConnected();
    }

    std::vector<ServiceInfo> Services(const OperationContext& context) override {
        context.Check();
        if (!att_->IsConnected()) throw BleError(ErrorCode::NotConnected, "Linux BLE device is not connected.");
        const std::vector<AttCharacteristicInfo> characteristics =
            att_->Characteristics(context.BoundedWaitMs(std::chrono::milliseconds(10000)));

        std::vector<ServiceInfo> services;
        std::map<std::string, std::size_t> index;
        for (std::size_t position = 0; position < characteristics.size(); ++position) {
            const AttCharacteristicInfo& item = characteristics[position];
            std::map<std::string, std::size_t>::iterator found = index.find(item.service_uuid);
            if (found == index.end()) {
                ServiceInfo service;
                service.uuid = item.service_uuid;
                services.push_back(service);
                index[item.service_uuid] = services.size() - 1;
                found = index.find(item.service_uuid);
            }
            CharacteristicInfo info;
            info.id.service_uuid = item.service_uuid;
            info.id.characteristic_uuid = item.characteristic_uuid;
            info.can_read = linux_support::HasProperty(item.properties, 0x02);
            info.can_write_request = linux_support::HasProperty(item.properties, 0x08);
            info.can_write_command = linux_support::HasProperty(item.properties, 0x04);
            info.can_notify = linux_support::HasProperty(item.properties, 0x10);
            info.can_indicate = linux_support::HasProperty(item.properties, 0x20);
            services[found->second].characteristics.push_back(info);
        }
        return services;
    }

    std::uint16_t GetMtu(const OperationContext& context) override {
        context.Check();
        return att_->PayloadMtu();
    }

    Bytes Read(const CharacteristicId& id, const OperationContext& context) override {
        context.Check();
        return att_->Read(id.service_uuid, id.characteristic_uuid,
                          context.BoundedWaitMs(std::chrono::milliseconds(10000)));
    }

    void WriteRequest(const CharacteristicId& id, const Bytes& data,
                      const OperationContext& context) override {
        context.Check();
        att_->WriteRequest(id.service_uuid, id.characteristic_uuid, data.empty() ? nullptr : data.data(),
                           data.size(), context.BoundedWaitMs(std::chrono::milliseconds(10000)));
    }

    void WriteCommand(const CharacteristicId& id, const Bytes& data,
                      const OperationContext& context) override {
        context.Check();
        att_->WriteCommand(id.service_uuid, id.characteristic_uuid, data.empty() ? nullptr : data.data(),
                           data.size(), context.BoundedWaitMs(std::chrono::milliseconds(10000)));
    }

    void Subscribe(const CharacteristicId& id, SubscriptionMode mode, ValueCallback callback,
                   const OperationContext& context) override {
        if (!callback) throw BleError(ErrorCode::InvalidArgument, "Notification callback is empty.");
        context.Check();
        const std::string key = Key(id);
        // AttChannel already invokes value callbacks on its dedicated notifier
        // thread. Dispatch through the gate there; the gate revokes in-flight
        // callbacks, it does not need a second worker thread.
        std::shared_ptr<CallbackGate> gate = std::make_shared<CallbackGate>();
        std::weak_ptr<CallbackGate> weak_gate = gate;
        ValueCallback dispatch = [weak_gate, callback](Bytes payload) {
            std::shared_ptr<CallbackGate> locked = weak_gate.lock();
            if (!locked) return;
            locked->Dispatch([callback, payload]() { callback(payload); });
        };

        std::shared_ptr<CallbackGate> previous;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const std::map<std::string, std::shared_ptr<CallbackGate> >::iterator found =
                subscriptions_.find(key);
            if (found != subscriptions_.end()) previous = found->second;
            subscriptions_[key] = gate;
        }
        if (previous) {
            try { att_->Unsubscribe(id.service_uuid, id.characteristic_uuid,
                                    context.BoundedWaitMs(std::chrono::milliseconds(5000))); } catch (...) {}
            previous->Close();
        }

        try {
            att_->Subscribe(id.service_uuid, id.characteristic_uuid,
                            mode == SubscriptionMode::Indication, dispatch,
                            context.BoundedWaitMs(std::chrono::milliseconds(10000)));
        } catch (...) {
            std::lock_guard<std::mutex> lock(mutex_);
            subscriptions_.erase(key);
            throw;
        }
    }

    void Unsubscribe(const CharacteristicId& id) override {
        std::shared_ptr<CallbackGate> gate;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const std::map<std::string, std::shared_ptr<CallbackGate> >::iterator found =
                subscriptions_.find(Key(id));
            if (found == subscriptions_.end()) return;
            gate = found->second;
            subscriptions_.erase(found);
        }
        // Close before touching the ATT link, matching Windows: a notification
        // that races with Unsubscribe must not be delivered after it returns.
        if (gate) gate->Close();
        try {
            att_->Unsubscribe(id.service_uuid, id.characteristic_uuid, kCallTimeoutMs);
        } catch (...) {
        }
    }

private:
    static std::string Key(const CharacteristicId& id) {
        return linux_support::NormalizeUuid(id.service_uuid) + "/" +
               linux_support::NormalizeUuid(id.characteristic_uuid);
    }

    void DisconnectNoThrow() noexcept {
        try { Disconnect(); } catch (...) {}
    }

    mutable std::mutex mutex_;
    DeviceInfo info_;
    std::string device_path_;
    BluezLink link_;
    std::shared_ptr<AttChannel> att_;
    std::map<std::string, std::shared_ptr<CallbackGate> > subscriptions_;
};

}  // namespace

PeripheralPtr CreateLinuxPeripheral(const DeviceInfo& info, const std::string& device_path) {
    return std::make_shared<LinuxPeripheral>(info, device_path);
}

} }  // namespace orb::ble

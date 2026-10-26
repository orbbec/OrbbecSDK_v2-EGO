#include "platform/vendor/VendorBackend.h"
#include "platform/vendor/LegacyAccess.h"
#include "platform/CallbackGate.h"
#include "platform/IBlePeripheral.h"
#include <orbble/OrbBle.h>
#include <algorithm>
#include <map>
#if defined(_WIN32)
#include "OperationDeadline.h"
#endif

namespace orb::ble {
namespace {
template<class Function> auto Invoke(const OperationContext& context, Function function) -> decltype(function()) {
    context.Check();
#if defined(_WIN32)
    OrbBle::WinRT::ScopedOperationDeadline budget(context.deadline);
#endif
    try {
        // The transition layer can check cancellation before entry. In-flight cancellation
        // on other platforms still follows the baseline implementation's native behavior.
        return function();
    } catch (const BleError&) { throw;
    } catch (const OrbBle::Exception::NotConnected& error) {
        throw BleError(ErrorCode::NotConnected, error.what());
    } catch (const OrbBle::Exception::ServiceNotFound& error) {
        throw BleError(ErrorCode::DeviceNotFound, error.what());
    } catch (const OrbBle::Exception::CharacteristicNotFound& error) {
        throw BleError(ErrorCode::DeviceNotFound, error.what());
    } catch (const OrbBle::Exception::DescriptorNotFound& error) {
        throw BleError(ErrorCode::DeviceNotFound, error.what());
    } catch (const OrbBle::Exception::OperationNotSupported& error) {
        throw BleError(ErrorCode::NotSupported, error.what());
#if defined(_WIN32)
    } catch (const OrbBle::WinRT::OperationTimedOut& error) {
        throw BleError(ErrorCode::Timeout, error.what());
#endif
    } catch (const std::exception& error) {
#if defined(__ANDROID__)
        const std::string message = error.what();
        if (message.rfind("Android Bluetooth is disabled or unavailable.", 0) == 0 ||
            message.rfind("Android Bluetooth LE scanner is unavailable.", 0) == 0)
            throw BleError(ErrorCode::BluetoothUnavailable, message);
#endif
        throw BleError(ErrorCode::OperationFailed, error.what());
    }
}

template<class Function> auto Cleanup(Function function) -> decltype(function()) {
#if defined(_WIN32)
    OrbBle::WinRT::ScopedCleanupDeadline budget;
#endif
    return Invoke({}, std::move(function));
}

DeviceInfo Metadata(OrbBle::Peripheral peripheral) {
    DeviceInfo info;
    info.name = peripheral.identifier();
    info.address = peripheral.address();
    info.id = info.address;
    info.rssi = peripheral.rssi();
    info.connectable = peripheral.is_connectable();
#if defined(__APPLE__)
    info.address_type = AddressType::Opaque;
#else
    switch (peripheral.address_type()) {
        case OrbBle::PUBLIC: info.address_type = AddressType::Public; break;
        case OrbBle::RANDOM: info.address_type = AddressType::Random; break;
        default: break;
    }
#endif
    return info;
}

class VendorPeripheral final : public IBlePeripheral {
public:
    explicit VendorPeripheral(OrbBle::Peripheral peripheral) : peripheral_(std::move(peripheral)) {}
    ~VendorPeripheral() override {
        // Scan-result wrappers never acquire a link just by being destroyed.
        if (owns_connection_ || !subscriptions_.empty()) { try { Disconnect(); } catch (...) {} }
    }
    DeviceInfo Info() const override { return Invoke({}, [this] { return Metadata(peripheral_); }); }
    void Connect(const OperationContext& context) override {
        context.Check();
        owns_connection_ = true;
        Invoke(context, [this] { peripheral_.connect(); });
    }
    void Disconnect() override {
        for (auto& item : subscriptions_) item.second->Close();
        subscriptions_.clear();
        // An explicit cleanup may also be requested by the Linux recovery path.
        Cleanup([this] { peripheral_.disconnect(); });
        owns_connection_ = false;
    }
    bool IsConnected() const override { return Invoke({}, [this] { return peripheral_.is_connected(); }); }
    std::vector<ServiceInfo> Services(const OperationContext& context) override {
        return Invoke(context, [this] {
            std::vector<ServiceInfo> result;
            for (auto service : peripheral_.services()) {
                ServiceInfo item{service.uuid(), {}};
                for (auto characteristic : service.characteristics()) {
                    item.characteristics.push_back({{item.uuid, characteristic.uuid()}, characteristic.can_read(),
                        characteristic.can_write_request(), characteristic.can_write_command(),
                        characteristic.can_notify(), characteristic.can_indicate()});
                }
                result.push_back(std::move(item));
            }
            return result;
        });
    }
    std::uint16_t GetMtu(const OperationContext& context) override {
        return Invoke(context, [this] { return peripheral_.mtu(); });
    }
    Bytes Read(const CharacteristicId& id, const OperationContext& context) override {
        return Invoke(context, [&] {
            auto data = peripheral_.read(id.service_uuid, id.characteristic_uuid);
            return Bytes(data.begin(), data.end());
        });
    }
    void WriteRequest(const CharacteristicId& id, const Bytes& data, const OperationContext& context) override {
        Invoke(context, [&] { peripheral_.write_request(id.service_uuid, id.characteristic_uuid, Array(data)); });
    }
    void WriteCommand(const CharacteristicId& id, const Bytes& data, const OperationContext& context) override {
        Invoke(context, [&] { peripheral_.write_command(id.service_uuid, id.characteristic_uuid, Array(data)); });
    }
    void Subscribe(const CharacteristicId& id, SubscriptionMode mode, ValueCallback callback,
                   const OperationContext& context) override {
        context.Check();
        if (!callback) throw BleError(ErrorCode::InvalidArgument, "Value callback is empty.");
        const auto key = Key(id);
        if (subscriptions_.count(key)) Unsubscribe(id);
        auto gate = std::make_shared<CallbackGate>();
        auto dispatch = [gate, callback = std::move(callback)](OrbBle::ByteArray data) {
            gate->Dispatch([&] { callback(Bytes(data.begin(), data.end())); });
        };
        // Keep the gate even after native failure so a partially installed callback is revoked.
        subscriptions_[key] = gate;
        try {
            Invoke(context, [&] {
                if (mode == SubscriptionMode::Indication) peripheral_.indicate(id.service_uuid, id.characteristic_uuid, dispatch);
                else peripheral_.notify(id.service_uuid, id.characteristic_uuid, dispatch);
            });
        } catch (const BleError& error) {
            if (error.code() == ErrorCode::NotSupported) {
                // Capability rejection happens before native installation. A
                // CCCD disable here could fail and prevent indication fallback.
                gate->Close();
                subscriptions_.erase(key);
            } else RevokeFailedSubscription(id, gate);
            throw;
        } catch (...) {
            RevokeFailedSubscription(id, gate);
            throw;
        }
    }
    void Unsubscribe(const CharacteristicId& id) override {
        auto found = subscriptions_.find(Key(id));
        if (found == subscriptions_.end()) return;
        found->second->Close();
        Cleanup([&] { peripheral_.unsubscribe(id.service_uuid, id.characteristic_uuid); });
        subscriptions_.erase(found);
    }
#if defined(__linux__) && !defined(__ANDROID__)
    void* Underlying() { return peripheral_.underlying(); }
#endif
private:
    void RevokeFailedSubscription(const CharacteristicId& id, const std::shared_ptr<CallbackGate>& gate) {
        gate->Close();
        try {
            Cleanup([&] { peripheral_.unsubscribe(id.service_uuid, id.characteristic_uuid); });
            subscriptions_.erase(Key(id));
        } catch (...) { /* Keep the closed gate for an explicit cleanup retry. */ }
    }
    static std::pair<std::string, std::string> Key(const CharacteristicId& id) {
        return std::make_pair(id.service_uuid, id.characteristic_uuid);
    }
    static OrbBle::ByteArray Array(const Bytes& data) {
        return data.empty() ? OrbBle::ByteArray{} : OrbBle::ByteArray(data.data(), data.size());
    }
    mutable OrbBle::Peripheral peripheral_;
    bool owns_connection_ = false;
    std::map<std::pair<std::string, std::string>, std::shared_ptr<CallbackGate>> subscriptions_;
};

class VendorAdapter final : public IBleAdapter {
public:
    explicit VendorAdapter(OrbBle::Adapter adapter) : adapter_(std::move(adapter)) {}
    ~VendorAdapter() override { try { StopScan(); } catch (...) {} }
    AdapterInfo Info() const override {
        return Invoke({}, [this] { return AdapterInfo{adapter_.address(), adapter_.identifier(), adapter_.address()}; });
    }
    bool IsPowered(const OperationContext& context) override { return Invoke(context, [this] { return adapter_.is_powered(); }); }
    void StartScan(ScanCallback callback, const OperationContext& context) override {
        context.Check();
        if (!callback) throw BleError(ErrorCode::InvalidArgument, "Scan callback is empty.");
        if (gate_ || started_) throw BleError(ErrorCode::Busy, "This adapter already owns a scan.");
        gate_ = std::make_shared<CallbackGate>();
        auto dispatch = [gate = gate_, callback](OrbBle::Peripheral peripheral, ScanEvent event) {
            gate->Dispatch([&] { callback(Metadata(peripheral), std::make_shared<VendorPeripheral>(peripheral), event); });
        };
        try {
            Invoke(context, [&] {
                adapter_.set_callback_on_scan_found([dispatch](OrbBle::Peripheral p) { dispatch(p, ScanEvent::Found); });
                adapter_.set_callback_on_scan_updated([dispatch](OrbBle::Peripheral p) { dispatch(p, ScanEvent::Updated); });
                started_ = true;
                adapter_.scan_start();
            });
        } catch (...) { try { StopScan(); } catch (...) {} throw; }
    }
    void StopScan() override {
        if (gate_) {
            gate_->Close();
            gate_.reset();
            adapter_.set_callback_on_scan_found({});
            adapter_.set_callback_on_scan_updated({});
        }
        if (started_) {
            Cleanup([this] { adapter_.scan_stop(); });
            started_ = false;
        }
    }
    bool IsScanning() const override { return Invoke({}, [this] { return adapter_.scan_is_active(); }); }
    std::vector<PeripheralPtr> ScanResults(const OperationContext& context) override {
        return Invoke(context, [this] {
            std::vector<PeripheralPtr> result;
            for (auto peripheral : adapter_.scan_get_results()) result.push_back(std::make_shared<VendorPeripheral>(peripheral));
            return result;
        });
    }
#if defined(__linux__) && !defined(__ANDROID__)
    void* Underlying() { return adapter_.underlying(); }
#endif
private:
    mutable OrbBle::Adapter adapter_;
    std::shared_ptr<CallbackGate> gate_;
    bool started_ = false;
};

class VendorBackend final : public IBleBackend {
public:
    std::string Name() const override { return "orbble"; }
    bool BluetoothAvailable(const OperationContext& context) override {
        return Invoke(context, [] { return OrbBle::Adapter::bluetooth_enabled(); });
    }
    std::vector<AdapterPtr> Adapters(const OperationContext& context) override {
        return Invoke(context, [] {
            std::vector<AdapterPtr> result;
            for (auto adapter : OrbBle::Adapter::get_adapters()) result.push_back(std::make_shared<VendorAdapter>(adapter));
            return result;
        });
    }
};
}  // namespace
BackendPtr CreateVendorBackend() { return std::make_shared<VendorBackend>(); }
PeripheralPtr WrapVendorPeripheral(OrbBle::Peripheral peripheral) {
    return peripheral.initialized() ? std::make_shared<VendorPeripheral>(std::move(peripheral)) : nullptr;
}
#if defined(__linux__) && !defined(__ANDROID__)
void* VendorPeripheralUnderlying(const PeripheralPtr& peripheral) {
    auto vendor = std::dynamic_pointer_cast<VendorPeripheral>(peripheral);
    if (!vendor) throw BleError(ErrorCode::NotSupported, "BlueZ fallback requires the vendor peripheral.");
    return vendor->Underlying();
}
void* VendorAdapterUnderlying(const AdapterPtr& adapter) {
    auto vendor = std::dynamic_pointer_cast<VendorAdapter>(adapter);
    if (!vendor) throw BleError(ErrorCode::NotSupported, "BlueZ fallback requires the vendor adapter.");
    return vendor->Underlying();
}
#endif
}  // namespace orb::ble

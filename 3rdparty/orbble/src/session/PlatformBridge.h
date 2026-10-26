#pragma once

#include "platform/BackendFactory.h"
#include "platform/IBlePeripheral.h"
#include "session/OperationBudget.h"
#if defined(__linux__) && !defined(__ANDROID__)
#include "platform/vendor/LegacyAccess.h"
#endif

namespace orb::vendor {

// Transitional bridge that keeps the baseline business code's vocabulary while
// routing every portable BLE operation through the internal interfaces. It holds
// no third-party object and no OS handle: only `shared_ptr` references to the
// internal interfaces, until the business layer calls `IBlePeripheral` /
// `IBleAdapter` directly.
inline ble::OperationContext CurrentOperationContext() {
    ble::OperationContext context;
    context.deadline = ble::OperationBudget::Current();
    return context;
}

class Peripheral {
public:
    Peripheral() = default;
    explicit Peripheral(ble::PeripheralPtr peripheral) : peripheral_(std::move(peripheral)) {}
    bool initialized() const noexcept { return static_cast<bool>(peripheral_); }
    ble::DeviceInfo info() const { return Get().Info(); }
    std::string identifier() const { return Get().Info().name; }
    std::string address() const { return Get().Info().address; }
    std::int16_t rssi() const { return Get().Info().rssi; }
    bool is_connectable() const { return Get().Info().connectable; }
    ble::AddressType address_type() const { return Get().Info().address_type; }
    void connect() { Get().Connect(CurrentOperationContext()); }
    void disconnect() { if (peripheral_) peripheral_->Disconnect(); }
    bool is_connected() const { return Get().IsConnected(); }
    std::vector<ble::ServiceInfo> services() { return Get().Services(CurrentOperationContext()); }
    std::uint16_t mtu() { return Get().GetMtu(CurrentOperationContext()); }
    ble::Bytes read(const std::string& service, const std::string& characteristic) {
        return Get().Read({service, characteristic}, CurrentOperationContext());
    }
    void write_request(const std::string& service, const std::string& characteristic, const ble::Bytes& data) {
        Get().WriteRequest({service, characteristic}, data, CurrentOperationContext());
    }
    void write_command(const std::string& service, const std::string& characteristic, const ble::Bytes& data) {
        Get().WriteCommand({service, characteristic}, data, CurrentOperationContext());
    }
    void notify(const std::string& service, const std::string& characteristic, ble::ValueCallback callback) {
        Get().Subscribe({service, characteristic}, ble::SubscriptionMode::Notification,
                        std::move(callback), CurrentOperationContext());
    }
    void indicate(const std::string& service, const std::string& characteristic, ble::ValueCallback callback) {
        Get().Subscribe({service, characteristic}, ble::SubscriptionMode::Indication,
                        std::move(callback), CurrentOperationContext());
    }
    void unsubscribe(const std::string& service, const std::string& characteristic) {
        Get().Unsubscribe({service, characteristic});
    }
#if defined(__linux__) && !defined(__ANDROID__)
    // Transitional access for the existing BlueZ cached-state/ATT fallbacks.
    // Native backends must move those fallbacks behind IBlePeripheral first.
    void* underlying() const { return ble::VendorPeripheralUnderlying(peripheral_); }
#endif
private:
    ble::IBlePeripheral& Get() const {
        if (!peripheral_) throw ble::BleError(ble::ErrorCode::NotConnected, "BLE peripheral is not initialized.");
        return *peripheral_;
    }
    ble::PeripheralPtr peripheral_;
};

class Adapter {
public:
    Adapter() = default;
    explicit Adapter(ble::AdapterPtr adapter) : adapter_(std::move(adapter)) {}
    bool initialized() const noexcept { return static_cast<bool>(adapter_); }
#if defined(__linux__) && !defined(__ANDROID__)
    void* underlying() const { return ble::VendorAdapterUnderlying(adapter_); }
#endif
private:
    ble::AdapterPtr adapter_;
};

}  // namespace orb::vendor

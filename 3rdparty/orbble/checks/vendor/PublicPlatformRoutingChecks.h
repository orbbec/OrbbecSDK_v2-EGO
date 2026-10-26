// Included after the production C API and the baseline controlled fixtures.
//
// Only the vendor-only subscription fixture lives here. The public contract checks
// that every backend must satisfy are in checks/session and run first.
#pragma once

#include "../session/PublicPlatformRoutingChecks.h"

namespace VendorPlatformRoutingChecks {
using namespace orb::ble;
using namespace std::chrono_literals;

class SubscriptionFixture final : public ControlledPeripheral {
public:
    SubscriptionFixture() : ControlledPeripheral("00:12:34:56:78:90") {}
    bool reject_notification = false, fail_subscription = false, fail_unsubscribe = false;
    int unsubscribes = 0;
    std::vector<std::function<void(OrbBle::ByteArray)>> pending_callbacks;
    void notify(const OrbBle::BluetoothUUID&, const OrbBle::BluetoothUUID&,
                std::function<void(OrbBle::ByteArray)> callback) override {
        if (reject_notification) throw OrbBle::Exception::OperationNotSupported();
        pending_callbacks.push_back(std::move(callback));
        if (fail_subscription) throw OrbBle::Exception::OperationFailed("partially installed subscription");
    }
    void indicate(const OrbBle::BluetoothUUID&, const OrbBle::BluetoothUUID&,
                  std::function<void(OrbBle::ByteArray)> callback) override { pending_callbacks.push_back(std::move(callback)); }
    void unsubscribe(const OrbBle::BluetoothUUID&, const OrbBle::BluetoothUUID&) override {
        ++unsubscribes;
        if (fail_unsubscribe) throw OrbBle::Exception::OperationFailed("unsubscribe retry");
    }
    void Emit() { for (auto& callback : pending_callbacks) callback(OrbBle::ByteArray("late")); }
};

static void SubscriptionChecks() {
    auto raw = std::make_shared<SubscriptionFixture>();
    auto peripheral = WrapVendorPeripheral(ControlledFacade(raw));
    peripheral->Connect({});
    const CharacteristicId id{kFixedProtocolServiceUuid, kFixedProtocolCharacteristicUuid};
    int delivered = 0;
    auto callback = [&](Bytes bytes) { Require(bytes.size() == 4, "vendor callback lost payload"); ++delivered; };
    raw->reject_notification = true;
    bool rejected = false;
    try { peripheral->Subscribe(id, SubscriptionMode::Notification, callback, {}); }
    catch (const BleError& error) { rejected = error.code() == ErrorCode::NotSupported; }
    Require(rejected && raw->unsubscribes == 0, "capability rejection wrote CCCD before indication fallback");
    peripheral->Subscribe(id, SubscriptionMode::Indication, callback, {});
    raw->Emit();
    Require(delivered == 1, "vendor indication did not deliver callback");
    raw->fail_unsubscribe = true;
    try { peripheral->Unsubscribe(id); } catch (const BleError&) {}
    raw->Emit();
    Require(delivered == 1, "failed unsubscribe allowed a late callback");
    raw->fail_unsubscribe = false;
    {
        // Cleanup must still reach the backend while the enclosing business budget
        // is already expired.
        OrbBle::WinRT::ScopedOperationDeadline budget(std::chrono::steady_clock::now() - 1ms);
        peripheral->Unsubscribe(id);
    }
    Require(raw->unsubscribes == 2, "failed unsubscribe was not retried outside the expired business budget");
    raw->reject_notification = false; raw->fail_subscription = true;
    bool failed = false;
    try { peripheral->Subscribe(id, SubscriptionMode::Notification, callback, {}); }
    catch (const BleError& error) { failed = error.code() == ErrorCode::OperationFailed; }
    raw->Emit();
    Require(failed && delivered == 1 && raw->unsubscribes == 3, "partial subscription failure leaked callback/CCCD");
    std::cout << "PASS vendor subscription capability, partial failure, callback revocation and cleanup retry" << std::endl;
}

static void Run() {
    SubscriptionChecks();
    PublicPlatformRoutingChecks::Run();
}
}  // namespace VendorPlatformRoutingChecks

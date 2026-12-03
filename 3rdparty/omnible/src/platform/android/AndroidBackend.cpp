#include "platform/android/AndroidBackend.h"
#include "platform/android/AndroidSupport.h"
#include "platform/CallbackGate.h"
#include "OmniBleAndroidBridge.h"

#include <android/log.h>

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace omnible { namespace ble {
namespace {

// The ATT MTU ceiling asked for on every link. 517 is the largest value the ATT
// specification allows, and a controller that cannot reach it answers with what
// it can, so asking high costs nothing and avoids a second round trip later.
const std::uint16_t kRequestedAttMtu = 517;

class AndroidAdapter final : public IBleAdapter {
public:
    AndroidAdapter() : scanning_(false) {}

    AdapterInfo Info() const override {
        AdapterInfo info;
        info.id = "android";
        info.name = "Android Bluetooth";
        return info;
    }

    bool IsPowered(const OperationContext& context) override {
        context.Check();
        return AndroidBridgeAvailable();
    }

    void StartScan(ScanCallback callback, const OperationContext& context) override {
        __android_log_print(ANDROID_LOG_DEBUG, "OmniBleAndroid",
                            "AndroidAdapter::StartScan");
        if (!callback) throw BleError(ErrorCode::InvalidArgument, "Scan callback is empty.");
        context.Check();
        std::shared_ptr<CallbackGate> gate = std::make_shared<CallbackGate>();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (scanning_) throw BleError(ErrorCode::Busy, "This Android adapter already owns a scan.");
            scanning_ = true;
            gate_ = gate;
            callback_ = callback;
        }
        try {
            // The bridge scans asynchronously, like the Windows and Linux
            // adapters, so the C API's scan window is what decides how long
            // discovery runs. Events are gated so StopScan cannot return while
            // a callback is still in flight.
            AndroidBridgeStartScan(
                [gate, callback](const DeviceInfo& device, bool is_new) {
                    gate->Dispatch([callback, device, is_new]() {
                        callback(device, PeripheralPtr(), is_new ? ScanEvent::Found : ScanEvent::Updated);
                    });
                },
                context);
            __android_log_print(ANDROID_LOG_DEBUG, "OmniBleAndroid",
                                "AndroidAdapter::StartScan bridge started");
        } catch (...) {
            __android_log_print(ANDROID_LOG_ERROR, "OmniBleAndroid",
                                "AndroidAdapter::StartScan failed");
            std::lock_guard<std::mutex> lock(mutex_);
            scanning_ = false;
            callback_ = ScanCallback();
            gate_.reset();
            devices_.clear();
            throw;
        }
    }

    void StopScan() override {
        __android_log_print(ANDROID_LOG_DEBUG, "OmniBleAndroid",
                            "AndroidAdapter::StopScan");
        std::shared_ptr<CallbackGate> gate;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            scanning_ = false;
            gate = gate_;
            callback_ = ScanCallback();
        }
        AndroidBridgeStopScan();
        if (gate) gate->Close();
        std::lock_guard<std::mutex> lock(mutex_);
        devices_ = AndroidBridgeScanResults();
        __android_log_print(ANDROID_LOG_DEBUG, "OmniBleAndroid",
                            "AndroidAdapter::StopScan results=%zu", devices_.size());
        gate_.reset();
    }

    bool IsScanning() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return scanning_;
    }

    std::vector<PeripheralPtr> ScanResults(const OperationContext& context) override {
        context.Check();
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<PeripheralPtr> result;
        for (std::size_t index = 0; index < devices_.size(); ++index) {
            result.push_back(CreateAndroidPeripheral(devices_[index]));
        }
        return result;
    }

private:
    mutable std::mutex mutex_;
    bool scanning_;
    std::vector<DeviceInfo> devices_;
    ScanCallback callback_;
    std::shared_ptr<CallbackGate> gate_;
};

class AndroidPeripheral final : public IBlePeripheral {
public:
    explicit AndroidPeripheral(DeviceInfo info) : info_(info), connected_(false), mtu_(0) {}

    ~AndroidPeripheral() override { try { Disconnect(); } catch (...) {} }

    DeviceInfo Info() const override { return info_; }

    void Connect(const OperationContext& context) override {
        context.Check();
        if (!AndroidBridgeConnect(info_.address, context)) {
            throw BleError(ErrorCode::NotConnected, "Android BLE connect failed.");
        }
        connected_ = true;
        mtu_.store(0);
        std::lock_guard<std::mutex> lock(mutex_);
        services_.clear();
        services_ready_ = false;
    }

    void Disconnect() override {
        AndroidBridgeDisconnect(info_.address);
        connected_ = false;
        mtu_.store(0);
        std::lock_guard<std::mutex> lock(mutex_);
        services_.clear();
        services_ready_ = false;
    }

    bool IsConnected() const override {
        // A remote drop is observed on the Java callback thread; the bridge's
        // per-address state is the source of truth, not the last connect result.
        return connected_ && AndroidBridgeIsConnected(info_.address);
    }

    // Discovered services never change while a link is up, and this method sits
    // on hot paths: the session's readiness check calls it before every GetMtu,
    // so an uncached implementation would repeat discovery — and anything paid
    // alongside it — on every validation.
    std::vector<ServiceInfo> Services(const OperationContext& context) override {
        context.Check();
        // A stale link reports disconnected through the bridge; failing here
        // gives the caller the real cause instead of a GATT failure later.
        if (!connected_ || !AndroidBridgeIsConnected(info_.address)) {
            connected_ = false;
            throw BleError(ErrorCode::NotConnected, "Android BLE link is not connected.");
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (services_ready_) return services_;
        }
        std::vector<ServiceInfo> services = AndroidBridgeServices(info_.address, context);
        // Android serializes GATT operations, so an MTU exchange issued while
        // discovery is still in flight is refused. Deferring it until the first
        // discovery has completed is what makes it land, and caching the service
        // list is what keeps it to one attempt per link. A refused exchange is
        // not fatal: the link keeps the stack default, which only caps how large
        // a single write can be.
        if (mtu_.load() == 0) {
            mtu_.store(AndroidBridgeRequestMtu(info_.address, kRequestedAttMtu, context));
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            services_ = services;
            services_ready_ = true;
        }
        return services;
    }

    std::uint16_t GetMtu(const OperationContext& context) override {
        context.Check();
        if (!connected_ || !AndroidBridgeIsConnected(info_.address)) {
            connected_ = false;
            throw BleError(ErrorCode::NotConnected, "Android BLE link is not connected.");
        }
        // Android exposes the negotiated ATT MTU including the 3-byte ATT
        // header; the vendor backend returns that value minus the header so the
        // public API reports payload capacity. Ask for the full ATT MTU here
        // (the unnegotiated default is 23) and strip the header to match.
        const std::uint16_t att_mtu = mtu_.load() != 0 ? mtu_.load() : 23;
        return att_mtu > 3 ? static_cast<std::uint16_t>(att_mtu - 3) : 0;
    }

    Bytes Read(const CharacteristicId& id, const OperationContext& context) override {
        context.Check();
        return AndroidBridgeRead(info_.address, id.service_uuid, id.characteristic_uuid, context);
    }

    void WriteRequest(const CharacteristicId& id, const Bytes& data, const OperationContext& context) override {
        context.Check();
        AndroidBridgeWrite(info_.address, id.service_uuid, id.characteristic_uuid, data, true, context);
    }

    void WriteCommand(const CharacteristicId& id, const Bytes& data, const OperationContext& context) override {
        context.Check();
        AndroidBridgeWrite(info_.address, id.service_uuid, id.characteristic_uuid, data, false, context);
    }

    void Subscribe(const CharacteristicId& id, SubscriptionMode mode, ValueCallback callback,
                   const OperationContext& context) override {
        if (!callback) throw BleError(ErrorCode::InvalidArgument, "Notification callback is empty.");
        context.Check();
        // A notification may race with Unsubscribe, so the callback is gated.
        std::shared_ptr<CallbackGate> gate = std::make_shared<CallbackGate>();
        ValueCallback dispatch = [gate, callback](Bytes payload) {
            gate->Dispatch([callback, payload]() { callback(payload); });
        };
        std::shared_ptr<CallbackGate> previous;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const std::map<std::string, std::shared_ptr<CallbackGate> >::iterator found = subscriptions_.find(Key(id));
            if (found != subscriptions_.end()) previous = found->second;
            subscriptions_[Key(id)] = gate;
        }
        if (previous) {
            try {
                AndroidBridgeUnsubscribe(info_.address, id.service_uuid, id.characteristic_uuid);
            } catch (...) {
            }
            previous->Close();
        }
        try {
            AndroidBridgeSubscribe(info_.address, id.service_uuid, id.characteristic_uuid,
                                   mode == SubscriptionMode::Indication, dispatch, context);
        } catch (...) {
            std::lock_guard<std::mutex> lock(mutex_);
            subscriptions_.erase(Key(id));
            throw;
        }
    }

    void Unsubscribe(const CharacteristicId& id) override {
        std::shared_ptr<CallbackGate> gate;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const std::map<std::string, std::shared_ptr<CallbackGate> >::iterator found = subscriptions_.find(Key(id));
            if (found == subscriptions_.end()) return;
            gate = found->second;
            subscriptions_.erase(found);
        }
        // Close first: a notification racing with Unsubscribe must not be
        // delivered after it returns.
        if (gate) gate->Close();
        AndroidBridgeUnsubscribe(info_.address, id.service_uuid, id.characteristic_uuid);
    }

private:
    static std::string Key(const CharacteristicId& id) {
        return android_support::NormalizeUuid(id.service_uuid) + "/" +
               android_support::NormalizeUuid(id.characteristic_uuid);
    }

    mutable std::mutex mutex_;
    DeviceInfo info_;
    std::atomic<bool> connected_;
    // Negotiated link MTU, or 0 while the link has not been raised. Matches the
    // vendor backend's requested ceiling so both produce the same payload cap.
    std::atomic<std::uint16_t> mtu_;
    std::vector<ServiceInfo> services_;
    bool services_ready_ = false;
    std::map<std::string, std::shared_ptr<CallbackGate> > subscriptions_;
};

class AndroidBackend final : public IBleBackend {
public:
    std::string Name() const override { return "android"; }

    bool BluetoothAvailable(const OperationContext& context) override {
        context.Check();
        return AndroidBridgeAvailable();
    }

    std::vector<AdapterPtr> Adapters(const OperationContext& context) override {
        context.Check();
        std::vector<AdapterPtr> result;
        if (AndroidBridgeAvailable()) result.push_back(std::make_shared<AndroidAdapter>());
        return result;
    }
};

}  // namespace

BackendPtr CreateAndroidBackend() { return std::make_shared<AndroidBackend>(); }

PeripheralPtr CreateAndroidPeripheral(const DeviceInfo& info) {
    return std::make_shared<AndroidPeripheral>(info);
}

} }  // namespace omnible::ble

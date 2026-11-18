#import <CoreBluetooth/CoreBluetooth.h>
#import <Foundation/Foundation.h>

#include "platform/apple/CoreBluetoothBackend.h"
#include "platform/apple/CoreBluetoothSupport.h"
#include "platform/CallbackGate.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace omnible { namespace ble {

namespace {

const char kCentralQueue[] = "omnible.ble.apple.central";
const std::int64_t kConnectTimeoutMs = 10000;
const std::int64_t kDiscoveryTimeoutMs = 5000;
const std::int64_t kValueTimeoutMs = 10000;
const std::int64_t kStateTimeoutMs = 5000;

std::string FromNSString(NSString* value) {
    if (value == nil) return std::string();
    const char* text = value.UTF8String;
    return text != nullptr ? std::string(text) : std::string();
}

std::string ToUuid(CBUUID* uuid) {
    if (uuid == nil) return std::string();
    return apple_support::NormalizeUuid(FromNSString(uuid.UUIDString));
}

NSData* ToNSData(const std::vector<std::uint8_t>& bytes) {
    if (bytes.empty()) return [NSData data];
    return [NSData dataWithBytes:bytes.data() length:bytes.size()];
}

Bytes FromNSData(NSData* data) {
    if (data == nil || data.length == 0) return Bytes();
    const std::uint8_t* bytes = static_cast<const std::uint8_t*>(data.bytes);
    return Bytes(bytes, bytes + data.length);
}


// A CoreBluetooth callback updates a pending slot, then returns immediately.
// The calling thread waits on the slot; it never blocks the CoreBluetooth
// queue, which would deadlock connection and discovery.
struct PendingSlot {
    std::mutex mutex;
    std::condition_variable ready;
    std::uint32_t kind = 0;
    bool done = false;
    bool succeeded = false;
    std::string message;
    Bytes value;

    std::uint32_t Kind() {
        std::lock_guard<std::mutex> lock(mutex);
        return kind;
    }

    void Complete(std::uint32_t expected_kind, bool ok, const std::string& text = std::string(),
                 Bytes bytes = Bytes()) {
        std::lock_guard<std::mutex> lock(mutex);
        if (done || kind != expected_kind) return;
        done = true;
        succeeded = ok;
        message = text;
        value.swap(bytes);
        ready.notify_all();
    }

    bool Wait(std::int64_t timeout_ms) {
        std::unique_lock<std::mutex> lock(mutex);
        return ready.wait_for(lock, std::chrono::milliseconds(timeout_ms), [this] { return done; });
    }

    bool Succeeded() {
        std::lock_guard<std::mutex> lock(mutex);
        return succeeded;
    }

    std::string Message() {
        std::lock_guard<std::mutex> lock(mutex);
        return message;
    }

    Bytes Value() {
        std::lock_guard<std::mutex> lock(mutex);
        return value;
    }
};

enum PendingSlotKind {
    kPendingConnect = 1,
    kPendingDiscovery = 2,
    kPendingRead = 3,
    kPendingWrite = 4,
    kPendingSubscription = 5
};

}  // namespace

} }  // namespace omnible::ble

namespace omnible { namespace ble {
class AppleAdapter;
class ApplePeripheral;
} }  // namespace omnible::ble

using omnible::ble::AppleAdapter;
using omnible::ble::ApplePeripheral;

// Objective-C declarations are only valid at global scope, so the delegate
// interfaces live outside omnible::ble. Their implementations follow the C++
// class definitions further down.
@interface OmniBleCentralDelegate : NSObject<CBCentralManagerDelegate>
@property (nonatomic, assign) AppleAdapter* adapter;
@end

@interface OmniBlePeripheralDelegate : NSObject<CBPeripheralDelegate>
@property (nonatomic, assign) void* owner;
@end

namespace omnible { namespace ble {

class ApplePeripheral final : public IBlePeripheral {
public:
    ApplePeripheral(DeviceInfo info, std::shared_ptr<AppleAdapter> adapter);
    ~ApplePeripheral() override;

    DeviceInfo Info() const override { return info_; }
    void Connect(const OperationContext& context) override;
    void Disconnect() override;
    bool IsConnected() const override;
    std::vector<ServiceInfo> Services(const OperationContext& context) override;
    std::uint16_t GetMtu(const OperationContext& context) override;
    Bytes Read(const CharacteristicId& id, const OperationContext& context) override;
    void WriteRequest(const CharacteristicId& id, const Bytes& data, const OperationContext& context) override;
    void WriteCommand(const CharacteristicId& id, const Bytes& data, const OperationContext& context) override;
    void Subscribe(const CharacteristicId& id, SubscriptionMode mode, ValueCallback callback,
                   const OperationContext& context) override;
    void Unsubscribe(const CharacteristicId& id) override;

    void SetPeripheral(CBPeripheral* peripheral);
    void CloseFromAdapter();

    void OnConnected(NSError* error);
    void OnDisconnected(NSError* error);
    void OnServicesDiscovered(NSError* error);
    void OnCharacteristicsDiscovered(CBService* service, NSError* error);
    void OnRead(CBCharacteristic* characteristic, NSError* error);
    void OnWrite(CBCharacteristic* characteristic, NSError* error);
    void OnNotify(CBCharacteristic* characteristic, NSError* error);

private:
    std::shared_ptr<PendingSlot> AdoptSlot(std::shared_ptr<PendingSlot>* target, std::uint32_t kind);
    CBCharacteristic* FindCharacteristic(const CharacteristicId& id) const;
    std::string Key(const CharacteristicId& id) const;
    CBPeripheral* NativePeripheral() const;

    mutable std::mutex mutex_;
    DeviceInfo info_;
    std::weak_ptr<AppleAdapter> adapter_;
    CBPeripheral* peripheral_;
    OmniBlePeripheralDelegate* delegate_;
    bool connected_;
    std::shared_ptr<PendingSlot> connect_slot_;
    std::shared_ptr<PendingSlot> discovery_slot_;
    std::shared_ptr<PendingSlot> value_slot_;
    std::size_t pending_characteristics_;
    std::map<std::string, ValueCallback> notifiers_;
    std::map<std::string, std::shared_ptr<CallbackGate> > subscriptions_;
    std::vector<ServiceInfo> services_;
};

class AppleAdapter final : public IBleAdapter, public std::enable_shared_from_this<AppleAdapter> {
public:
    AppleAdapter();
    ~AppleAdapter() override;

    AdapterInfo Info() const override;
    bool IsPowered(const OperationContext& context) override;
    void StartScan(ScanCallback callback, const OperationContext& context) override;
    void StopScan() override;
    bool IsScanning() const override;
    std::vector<PeripheralPtr> ScanResults(const OperationContext& context) override;

    CBCentralManager* Manager() const { return manager_; }
    void OnState(CBManagerState state);
    void OnPeripheral(CBPeripheral* peripheral, NSDictionary<NSString*, id>* advertisementData,
                      NSNumber* rssi);
    void OnConnectedPeripheral(CBPeripheral* peripheral, NSError* error);
    void OnFailedToConnectPeripheral(CBPeripheral* peripheral, NSError* error);
    void OnDisconnectedPeripheral(CBPeripheral* peripheral, NSError* error);
    PeripheralPtr MakePeripheral(const DeviceInfo& info);

private:
    void CloseAllPeripherals();
    bool WaitPoweredOn(std::int64_t timeout_ms);
    bool WaitPoweredOn(std::unique_lock<std::mutex>& lock, std::int64_t timeout_ms);
    mutable std::mutex mutex_;
    std::condition_variable state_changed_;
    dispatch_queue_t queue_;
    CBCentralManager* manager_;
    OmniBleCentralDelegate* delegate_;
    CBManagerState state_;
    bool scanning_;
    std::vector<DeviceInfo> devices_;
    std::map<std::string, CBPeripheral*> peripherals_;
    std::map<std::string, std::size_t> index_;
    std::vector<std::weak_ptr<ApplePeripheral> > live_peripherals_;
    ScanCallback callback_;
    std::shared_ptr<CallbackGate> gate_;
};

std::shared_ptr<AppleAdapter> MakeAppleAdapter() {
    return std::make_shared<AppleAdapter>();
}

} }  // namespace omnible::ble

@implementation OmniBleCentralDelegate

- (void)centralManagerDidUpdateState:(CBCentralManager*)central {
    if (_adapter != nullptr) _adapter->OnState(central.state);
}

- (void)centralManager:(CBCentralManager*)central
 didDiscoverPeripheral:(CBPeripheral*)peripheral
    advertisementData:(NSDictionary<NSString*, id>*)advertisementData
                 RSSI:(NSNumber*)rssi {
    (void)central;
    if (_adapter != nullptr) _adapter->OnPeripheral(peripheral, advertisementData, rssi);
}

- (void)centralManager:(CBCentralManager*)central
  didConnectPeripheral:(CBPeripheral*)peripheral {
    (void)central;
    if (_adapter != nullptr) _adapter->OnConnectedPeripheral(peripheral, nil);
}

- (void)centralManager:(CBCentralManager*)central
  didFailToConnectPeripheral:(CBPeripheral*)peripheral
                       error:(NSError*)error {
    (void)central;
    if (_adapter != nullptr) _adapter->OnFailedToConnectPeripheral(peripheral, error);
}

- (void)centralManager:(CBCentralManager*)central
  didDisconnectPeripheral:(CBPeripheral*)peripheral
                   error:(NSError*)error {
    (void)central;
    if (_adapter != nullptr) _adapter->OnDisconnectedPeripheral(peripheral, error);
}

@end

@implementation OmniBlePeripheralDelegate

- (void)peripheral:(CBPeripheral*)peripheral didDiscoverServices:(NSError*)error {
    (void)peripheral;
    if (_owner != nullptr) static_cast<ApplePeripheral*>(_owner)->OnServicesDiscovered(error);
}

- (void)peripheral:(CBPeripheral*)peripheral
 didDiscoverCharacteristicsForService:(CBService*)service
                               error:(NSError*)error {
    (void)peripheral;
    if (_owner != nullptr) static_cast<ApplePeripheral*>(_owner)->OnCharacteristicsDiscovered(service, error);
}

- (void)peripheral:(CBPeripheral*)peripheral
 didUpdateValueForCharacteristic:(CBCharacteristic*)characteristic
                           error:(NSError*)error {
    (void)peripheral;
    if (_owner != nullptr) static_cast<ApplePeripheral*>(_owner)->OnRead(characteristic, error);
}

- (void)peripheral:(CBPeripheral*)peripheral
 didWriteValueForCharacteristic:(CBCharacteristic*)characteristic
                          error:(NSError*)error {
    (void)peripheral;
    if (_owner != nullptr) static_cast<ApplePeripheral*>(_owner)->OnWrite(characteristic, error);
}

- (void)peripheral:(CBPeripheral*)peripheral
 didUpdateNotificationStateForCharacteristic:(CBCharacteristic*)characteristic
                                       error:(NSError*)error {
    (void)peripheral;
    if (_owner != nullptr) static_cast<ApplePeripheral*>(_owner)->OnNotify(characteristic, error);
}

@end

namespace omnible { namespace ble {

AppleAdapter::AppleAdapter()
    : queue_(nil), manager_(nil), delegate_(nil), state_(CBManagerStateUnknown), scanning_(false) {
    queue_ = dispatch_queue_create(kCentralQueue, DISPATCH_QUEUE_SERIAL);
    delegate_ = [[OmniBleCentralDelegate alloc] init];
    delegate_.adapter = this;
    manager_ = [[CBCentralManager alloc] initWithDelegate:delegate_ queue:queue_ options:nil];
}

AppleAdapter::~AppleAdapter() {
    CloseAllPeripherals();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        scanning_ = false;
        callback_ = ScanCallback();
    }
    if (manager_ != nil) [manager_ stopScan];
    // Detach the delegate before the C++ object goes away: a late callback
    // must not reach freed memory.
    manager_.delegate = nil;
    manager_ = nil;
    delegate_.adapter = nullptr;
    delegate_ = nil;
}

AdapterInfo AppleAdapter::Info() const {
    AdapterInfo info;
    info.id = "apple";
    info.name = "CoreBluetooth";
    return info;
}

bool AppleAdapter::IsPowered(const OperationContext& context) {
    context.Check();
    const std::int64_t timeout = context.BoundedWaitMs(std::chrono::milliseconds(kStateTimeoutMs));
    return WaitPoweredOn(timeout);
}

bool AppleAdapter::WaitPoweredOn(std::int64_t timeout_ms) {
    std::unique_lock<std::mutex> lock(mutex_);
    return WaitPoweredOn(lock, timeout_ms);
}

bool AppleAdapter::WaitPoweredOn(std::unique_lock<std::mutex>& lock, std::int64_t timeout_ms) {
    return state_changed_.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                                   [this] { return state_ != CBManagerStateUnknown; }) &&
           state_ == CBManagerStatePoweredOn;
}

void AppleAdapter::StartScan(ScanCallback callback, const OperationContext& context) {
    if (!callback) throw BleError(ErrorCode::InvalidArgument, "Scan callback is empty.");
    context.Check();
    std::shared_ptr<CallbackGate> gate = std::make_shared<CallbackGate>();
    {
        std::unique_lock<std::mutex> lock(mutex_);
        if (scanning_) throw BleError(ErrorCode::Busy, "This Apple adapter already owns a scan.");
        if (!WaitPoweredOn(lock, context.BoundedWaitMs(std::chrono::milliseconds(kStateTimeoutMs)))) {
            throw BleError(ErrorCode::BluetoothUnavailable, "CoreBluetooth is not powered on.");
        }
        scanning_ = true;
        gate_ = gate;
        callback_ = callback;
    }
    [manager_ scanForPeripheralsWithServices:nil
                                     options:@{CBCentralManagerScanOptionAllowDuplicatesKey : @YES}];
}

void AppleAdapter::StopScan() {
    std::shared_ptr<CallbackGate> gate;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!scanning_ && !gate_) return;
        scanning_ = false;
        callback_ = ScanCallback();
        gate = gate_;
        gate_.reset();
    }
    if (manager_ != nil) [manager_ stopScan];
    if (gate) gate->Close();
}

bool AppleAdapter::IsScanning() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return scanning_;
}

std::vector<PeripheralPtr> AppleAdapter::ScanResults(const OperationContext& context) {
    context.Check();
    std::vector<DeviceInfo> snapshot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot = devices_;
    }
    std::vector<PeripheralPtr> result;
    for (std::size_t index = 0; index < snapshot.size(); ++index) {
        result.push_back(MakePeripheral(snapshot[index]));
    }
    return result;
}

void AppleAdapter::OnState(CBManagerState state) {
    std::lock_guard<std::mutex> lock(mutex_);
    state_ = state;
    state_changed_.notify_all();
}

void AppleAdapter::OnPeripheral(CBPeripheral* peripheral, NSDictionary<NSString*, id>* advertisementData,
                                NSNumber* rssi) {
    if (peripheral == nil) return;
    DeviceInfo info;
    info.id = apple_support::OpaqueId(FromNSString(peripheral.identifier.UUIDString));
    info.address = info.id;
    NSString* advertised_name = advertisementData[CBAdvertisementDataLocalNameKey];
    info.name = [advertised_name isKindOfClass:NSString.class] ? FromNSString(advertised_name)
                                                               : FromNSString(peripheral.name);
    info.rssi = rssi != nil ? static_cast<std::int16_t>(rssi.intValue) : 0;
    info.address_type = AddressType::Opaque;
    NSNumber* connectable = advertisementData[CBAdvertisementDataIsConnectable];
    info.connectable = connectable != nil && connectable.boolValue == YES;

    ScanCallback callback;
    std::shared_ptr<CallbackGate> gate;
    ScanEvent event = ScanEvent::Found;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        // AllowDuplicates makes the same peripheral reappear every interval;
        // only the first sighting is Found, later ones are Updated.
        if (index_.find(info.id) != index_.end()) event = ScanEvent::Updated;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const std::map<std::string, std::size_t>::iterator found = index_.find(info.id);
        if (found == index_.end()) {
            index_[info.id] = devices_.size();
            devices_.push_back(info);
        } else {
            devices_[found->second] = info;
        }
        peripherals_[info.id] = peripheral;
        callback = callback_;
        gate = gate_;
    }
    if (gate && callback) {
        gate->Dispatch([callback, info, event]() { callback(info, PeripheralPtr(), event); });
    }
}

void AppleAdapter::OnConnectedPeripheral(CBPeripheral* peripheral, NSError* error) {
    if (peripheral == nil) return;
    std::vector<std::shared_ptr<ApplePeripheral> > targets;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const std::string id = apple_support::OpaqueId(FromNSString(peripheral.identifier.UUIDString));
        for (std::size_t index = 0; index < live_peripherals_.size(); ++index) {
            std::shared_ptr<ApplePeripheral> candidate = live_peripherals_[index].lock();
            if (candidate && candidate->Info().id == id) targets.push_back(candidate);
        }
    }
    for (std::size_t index = 0; index < targets.size(); ++index) targets[index]->OnConnected(error);
}

void AppleAdapter::OnFailedToConnectPeripheral(CBPeripheral* peripheral, NSError* error) {
    if (peripheral == nil) return;
    std::vector<std::shared_ptr<ApplePeripheral> > targets;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const std::string id = apple_support::OpaqueId(FromNSString(peripheral.identifier.UUIDString));
        for (std::size_t index = 0; index < live_peripherals_.size(); ++index) {
            std::shared_ptr<ApplePeripheral> candidate = live_peripherals_[index].lock();
            if (candidate && candidate->Info().id == id) targets.push_back(candidate);
        }
    }
    for (std::size_t index = 0; index < targets.size(); ++index) targets[index]->OnConnected(error);
}

void AppleAdapter::OnDisconnectedPeripheral(CBPeripheral* peripheral, NSError* error) {
    if (peripheral == nil) return;
    std::vector<std::shared_ptr<ApplePeripheral> > targets;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const std::string id = apple_support::OpaqueId(FromNSString(peripheral.identifier.UUIDString));
        for (std::size_t index = 0; index < live_peripherals_.size(); ++index) {
            std::shared_ptr<ApplePeripheral> candidate = live_peripherals_[index].lock();
            if (candidate && candidate->Info().id == id) targets.push_back(candidate);
        }
    }
    for (std::size_t index = 0; index < targets.size(); ++index) targets[index]->OnDisconnected(error);
}

PeripheralPtr AppleAdapter::MakePeripheral(const DeviceInfo& info) {
    std::shared_ptr<AppleAdapter> self = shared_from_this();
    std::shared_ptr<ApplePeripheral> peripheral = std::make_shared<ApplePeripheral>(info, self);
    CBPeripheral* native = nil;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const std::map<std::string, CBPeripheral*>::iterator found = peripherals_.find(info.id);
        if (found != peripherals_.end()) native = found->second;
        live_peripherals_.push_back(peripheral);
    }
    if (native != nil) peripheral->SetPeripheral(native);
    return peripheral;
}

void AppleAdapter::CloseAllPeripherals() {
    std::vector<std::weak_ptr<ApplePeripheral> > live;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        live.swap(live_peripherals_);
    }
    for (std::size_t index = 0; index < live.size(); ++index) {
        std::shared_ptr<ApplePeripheral> peripheral = live[index].lock();
        if (peripheral) peripheral->CloseFromAdapter();
    }
}
ApplePeripheral::ApplePeripheral(DeviceInfo info, std::shared_ptr<AppleAdapter> adapter)
    : info_(info), adapter_(adapter), peripheral_(nil), delegate_(nil), connected_(false),
      pending_characteristics_(0) {}

ApplePeripheral::~ApplePeripheral() {
    CloseFromAdapter();
}

void ApplePeripheral::SetPeripheral(CBPeripheral* peripheral) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (peripheral_ == peripheral) return;
    if (delegate_ != nil && peripheral_ != nil) peripheral_.delegate = nil;
    peripheral_ = peripheral;
    if (peripheral_ != nil) {
        if (delegate_ == nil) {
            delegate_ = [[OmniBlePeripheralDelegate alloc] init];
            delegate_.owner = this;
        }
        peripheral_.delegate = delegate_;
    }
}

CBPeripheral* ApplePeripheral::NativePeripheral() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return peripheral_;
}

std::shared_ptr<PendingSlot> ApplePeripheral::AdoptSlot(std::shared_ptr<PendingSlot>* target,
                                                       std::uint32_t kind) {
    std::shared_ptr<PendingSlot> slot = std::make_shared<PendingSlot>();
    std::lock_guard<std::mutex> lock(mutex_);
    slot->kind = kind;
    *target = slot;
    return slot;
}

void ApplePeripheral::CloseFromAdapter() {
    std::shared_ptr<PendingSlot> connect;
    std::shared_ptr<PendingSlot> discovery;
    std::shared_ptr<PendingSlot> value;
    std::vector<std::shared_ptr<CallbackGate> > gates;
    CBPeripheral* peripheral = nil;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        connect = connect_slot_;
        discovery = discovery_slot_;
        value = value_slot_;
        connect_slot_.reset();
        discovery_slot_.reset();
        value_slot_.reset();
        for (std::map<std::string, std::shared_ptr<CallbackGate> >::iterator it = subscriptions_.begin();
             it != subscriptions_.end(); ++it) {
            gates.push_back(it->second);
        }
        subscriptions_.clear();
        notifiers_.clear();
        connected_ = false;
        peripheral = peripheral_;
        peripheral_ = nil;
    }
    // Wake any blocked caller before releasing the native object.
    if (connect) connect->Complete(connect->Kind(), false, "Apple peripheral was released.");
    if (discovery) discovery->Complete(discovery->Kind(), false, "Apple peripheral was released.");
    if (value) value->Complete(value->Kind(), false, "Apple peripheral was released.");
    for (std::size_t index = 0; index < gates.size(); ++index) gates[index]->Close();
    if (peripheral != nil) {
        std::shared_ptr<AppleAdapter> adapter = adapter_.lock();
        CBCentralManager* manager = adapter ? adapter->Manager() : nil;
        const CBPeripheralState state = peripheral.state;
        peripheral.delegate = nil;
        if (manager != nil && state != CBPeripheralStateDisconnected) {
            [manager cancelPeripheralConnection:peripheral];
        }
    }
    delegate_.owner = nullptr;
    delegate_ = nil;
}

void ApplePeripheral::Connect(const OperationContext& context) {
    context.Check();
    std::shared_ptr<AppleAdapter> adapter = adapter_.lock();
    if (!adapter) throw BleError(ErrorCode::NotConnected, "Apple adapter was released.");
    CBCentralManager* manager = adapter->Manager();
    if (manager == nil) throw BleError(ErrorCode::BluetoothUnavailable, "CoreBluetooth is unavailable.");
    CBPeripheral* peripheral = NativePeripheral();
    if (peripheral == nil) throw BleError(ErrorCode::DeviceNotFound, "Apple peripheral is unavailable.");
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (connected_ && peripheral.state == CBPeripheralStateConnected) return;
    }
    std::shared_ptr<PendingSlot> slot = AdoptSlot(&connect_slot_, kPendingConnect);
    [manager connectPeripheral:peripheral options:nil];
    const std::int64_t timeout = context.BoundedWaitMs(std::chrono::milliseconds(kConnectTimeoutMs));
    if (!slot->Wait(timeout)) {
        [manager cancelPeripheralConnection:peripheral];
        std::lock_guard<std::mutex> lock(mutex_);
        if (connect_slot_ == slot) connect_slot_.reset();
        throw BleError(ErrorCode::Timeout, "Timed out connecting to the Apple peripheral.");
    }
    const bool ok = slot->Succeeded();
    const std::string message = slot->Message();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (connect_slot_ == slot) connect_slot_.reset();
        connected_ = ok;
    }
    if (!ok) {
        throw BleError(ErrorCode::NotConnected,
                       message.empty() ? std::string("Apple peripheral connection failed.") : message);
    }
}

void ApplePeripheral::Disconnect() {
    std::shared_ptr<AppleAdapter> adapter = adapter_.lock();
    CBCentralManager* manager = adapter ? adapter->Manager() : nil;
    CBPeripheral* peripheral = NativePeripheral();
    std::vector<std::shared_ptr<CallbackGate> > gates;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        connected_ = false;
        services_.clear();
        notifiers_.clear();
        for (std::map<std::string, std::shared_ptr<CallbackGate> >::iterator it = subscriptions_.begin();
             it != subscriptions_.end(); ++it) {
            gates.push_back(it->second);
        }
        subscriptions_.clear();
    }
    // Revoke subscriptions before the connection teardown so a late
    // notification cannot be delivered after Disconnect returns.
    for (std::size_t index = 0; index < gates.size(); ++index) gates[index]->Close();
    if (manager != nil && peripheral != nil && peripheral.state != CBPeripheralStateDisconnected) {
        [manager cancelPeripheralConnection:peripheral];
    }
}

bool ApplePeripheral::IsConnected() const {
    CBPeripheral* peripheral = NativePeripheral();
    std::lock_guard<std::mutex> lock(mutex_);
    return connected_ && peripheral != nil && peripheral.state == CBPeripheralStateConnected;
}

std::vector<ServiceInfo> ApplePeripheral::Services(const OperationContext& context) {
    context.Check();
    CBPeripheral* peripheral = NativePeripheral();
    if (peripheral == nil) throw BleError(ErrorCode::NotConnected, "Apple peripheral is unavailable.");
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!services_.empty()) return services_;
    }
    std::shared_ptr<PendingSlot> slot = AdoptSlot(&discovery_slot_, kPendingDiscovery);
    [peripheral discoverServices:nil];
    if (!slot->Wait(context.BoundedWaitMs(std::chrono::milliseconds(kDiscoveryTimeoutMs)))) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (discovery_slot_ == slot) discovery_slot_.reset();
        throw BleError(ErrorCode::Timeout, "Timed out discovering Apple services.");
    }
    const bool ok = slot->Succeeded();
    const std::string message = slot->Message();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (discovery_slot_ == slot) discovery_slot_.reset();
    }
    if (!ok) {
        throw BleError(ErrorCode::OperationFailed,
                       message.empty() ? std::string("Apple service discovery failed.") : message);
    }
    std::lock_guard<std::mutex> lock(mutex_);
    return services_;
}

std::uint16_t ApplePeripheral::GetMtu(const OperationContext& context) {
    context.Check();
    CBPeripheral* peripheral = NativePeripheral();
    if (peripheral == nil) return 23;
    // Match the vendor backend: Apple reports writable payload capacity and the
    // baseline returns that value unchanged for the write-without-response type.
    // The C API treats the backend value as the payload MTU, so no ATT header is
    // added back here.
    const NSUInteger capacity = [peripheral maximumWriteValueLengthForType:CBCharacteristicWriteWithoutResponse];
    if (capacity == 0) return 23;
    return static_cast<std::uint16_t>(capacity > 65535 ? 65535 : capacity);
}
CBCharacteristic* ApplePeripheral::FindCharacteristic(const CharacteristicId& id) const {
    CBPeripheral* peripheral = NativePeripheral();
    if (peripheral == nil) return nil;
    const std::string service_uuid = apple_support::NormalizeUuid(id.service_uuid);
    const std::string characteristic_uuid = apple_support::NormalizeUuid(id.characteristic_uuid);
    for (CBService* service in peripheral.services) {
        if (ToUuid(service.UUID) != service_uuid) continue;
        for (CBCharacteristic* characteristic in service.characteristics) {
            if (ToUuid(characteristic.UUID) == characteristic_uuid) return characteristic;
        }
    }
    return nil;
}

std::string ApplePeripheral::Key(const CharacteristicId& id) const {
    return apple_support::NormalizeUuid(id.service_uuid) + "/" +
           apple_support::NormalizeUuid(id.characteristic_uuid);
}

Bytes ApplePeripheral::Read(const CharacteristicId& id, const OperationContext& context) {
    context.Check();
    CBPeripheral* peripheral = NativePeripheral();
    CBCharacteristic* characteristic = FindCharacteristic(id);
    if (peripheral == nil || characteristic == nil) {
        throw BleError(ErrorCode::NotConnected, "Apple characteristic not found.");
    }
    std::shared_ptr<PendingSlot> slot = AdoptSlot(&value_slot_, kPendingRead);
    [peripheral readValueForCharacteristic:characteristic];
    if (!slot->Wait(context.BoundedWaitMs(std::chrono::milliseconds(kValueTimeoutMs)))) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (value_slot_ == slot) value_slot_.reset();
        throw BleError(ErrorCode::Timeout, "Timed out reading the Apple characteristic.");
    }
    const bool ok = slot->Succeeded();
    const std::string message = slot->Message();
    const Bytes value = slot->Value();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (value_slot_ == slot) value_slot_.reset();
    }
    if (!ok) {
        throw BleError(ErrorCode::OperationFailed,
                       message.empty() ? std::string("Apple characteristic read failed.") : message);
    }
    return value;
}

void ApplePeripheral::WriteRequest(const CharacteristicId& id, const Bytes& data,
                                   const OperationContext& context) {
    context.Check();
    CBPeripheral* peripheral = NativePeripheral();
    CBCharacteristic* characteristic = FindCharacteristic(id);
    if (peripheral == nil || characteristic == nil) {
        throw BleError(ErrorCode::NotConnected, "Apple characteristic not found.");
    }
    std::shared_ptr<PendingSlot> slot = AdoptSlot(&value_slot_, kPendingWrite);
    [peripheral writeValue:ToNSData(data) forCharacteristic:characteristic type:CBCharacteristicWriteWithResponse];
    if (!slot->Wait(context.BoundedWaitMs(std::chrono::milliseconds(kValueTimeoutMs)))) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (value_slot_ == slot) value_slot_.reset();
        throw BleError(ErrorCode::Timeout, "Timed out writing the Apple characteristic.");
    }
    const bool ok = slot->Succeeded();
    const std::string message = slot->Message();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (value_slot_ == slot) value_slot_.reset();
    }
    if (!ok) {
        throw BleError(ErrorCode::OperationFailed,
                       message.empty() ? std::string("Apple characteristic write failed.") : message);
    }
}

void ApplePeripheral::WriteCommand(const CharacteristicId& id, const Bytes& data,
                                   const OperationContext& context) {
    context.Check();
    CBPeripheral* peripheral = NativePeripheral();
    CBCharacteristic* characteristic = FindCharacteristic(id);
    if (peripheral == nil || characteristic == nil) {
        throw BleError(ErrorCode::NotConnected, "Apple characteristic not found.");
    }
    // A write without response has no completion callback; return once the
    // stack has accepted it.
    [peripheral writeValue:ToNSData(data) forCharacteristic:characteristic type:CBCharacteristicWriteWithoutResponse];
}

void ApplePeripheral::Subscribe(const CharacteristicId& id, SubscriptionMode mode, ValueCallback callback,
                                const OperationContext& context) {
    if (!callback) throw BleError(ErrorCode::InvalidArgument, "Notification callback is empty.");
    context.Check();
    (void)mode;
    CBPeripheral* peripheral = NativePeripheral();
    CBCharacteristic* characteristic = FindCharacteristic(id);
    if (peripheral == nil || characteristic == nil) {
        throw BleError(ErrorCode::NotConnected, "Apple characteristic not found.");
    }
    std::shared_ptr<CallbackGate> gate = std::make_shared<CallbackGate>();
    const std::string key = Key(id);
    std::shared_ptr<CallbackGate> previous;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const std::map<std::string, std::shared_ptr<CallbackGate> >::iterator found = subscriptions_.find(key);
        if (found != subscriptions_.end()) previous = found->second;
        subscriptions_[key] = gate;
        notifiers_[key] = callback;
    }
    if (previous) previous->Close();
    std::shared_ptr<PendingSlot> slot = AdoptSlot(&value_slot_, kPendingSubscription);
    [peripheral setNotifyValue:YES forCharacteristic:characteristic];
    if (!slot->Wait(context.BoundedWaitMs(std::chrono::milliseconds(kValueTimeoutMs)))) {
        std::lock_guard<std::mutex> lock(mutex_);
        subscriptions_.erase(key);
        notifiers_.erase(key);
        if (value_slot_ == slot) value_slot_.reset();
        throw BleError(ErrorCode::Timeout, "Timed out enabling Apple notifications.");
    }
    const bool ok = slot->Succeeded();
    const std::string message = slot->Message();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (value_slot_ == slot) value_slot_.reset();
        if (!ok) {
            subscriptions_.erase(key);
            notifiers_.erase(key);
        }
    }
    if (!ok) {
        throw BleError(ErrorCode::OperationFailed,
                       message.empty() ? std::string("Apple notification subscription failed.") : message);
    }
}

void ApplePeripheral::Unsubscribe(const CharacteristicId& id) {
    std::shared_ptr<CallbackGate> gate;
    std::string key;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        key = Key(id);
        const std::map<std::string, std::shared_ptr<CallbackGate> >::iterator found = subscriptions_.find(key);
        if (found == subscriptions_.end()) return;
        gate = found->second;
        subscriptions_.erase(found);
        notifiers_.erase(key);
    }
    // Close first: a notification racing with Unsubscribe must not be
    // delivered after it returns.
    if (gate) gate->Close();
    CBPeripheral* peripheral = NativePeripheral();
    CBCharacteristic* characteristic = FindCharacteristic(id);
    if (peripheral != nil && characteristic != nil) {
        [peripheral setNotifyValue:NO forCharacteristic:characteristic];
    }
}

void ApplePeripheral::OnConnected(NSError* error) {
    std::shared_ptr<PendingSlot> slot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        slot = connect_slot_;
    }
    if (!slot) return;
    if (error != nil) {
        slot->Complete(kPendingConnect, false, FromNSString(error.localizedDescription));
    } else {
        slot->Complete(kPendingConnect, true);
    }
}

void ApplePeripheral::OnDisconnected(NSError* error) {
    (void)error;
    std::vector<std::shared_ptr<CallbackGate> > gates;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        connected_ = false;
        for (std::map<std::string, std::shared_ptr<CallbackGate> >::iterator it = subscriptions_.begin();
             it != subscriptions_.end(); ++it) {
            gates.push_back(it->second);
        }
        subscriptions_.clear();
        notifiers_.clear();
    }
    for (std::size_t index = 0; index < gates.size(); ++index) gates[index]->Close();
}

void ApplePeripheral::OnServicesDiscovered(NSError* error) {
    std::shared_ptr<PendingSlot> slot;
    CBPeripheral* peripheral = nil;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        slot = discovery_slot_;
        peripheral = peripheral_;
    }
    if (!slot) return;
    if (error != nil || peripheral == nil) {
        pending_characteristics_ = 0;
        slot->Complete(kPendingDiscovery, false, error != nil ? FromNSString(error.localizedDescription)
                                           : std::string("Apple peripheral is unavailable."));
        return;
    }
    // Service discovery and characteristic discovery are two phases. This
    // callback starts the second; the waiting caller resumes after every
    // service has reported its characteristics.
    std::size_t pending_characteristics = 0;
    for (CBService* service in peripheral.services) {
        [peripheral discoverCharacteristics:nil forService:service];
        ++pending_characteristics;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    services_.clear();
    for (CBService* service in peripheral.services) {
        ServiceInfo info;
        info.uuid = ToUuid(service.UUID);
        services_.push_back(info);
    }
    pending_characteristics_ = pending_characteristics;
    if (pending_characteristics_ == 0) slot->Complete(kPendingDiscovery, true);
}
void ApplePeripheral::OnCharacteristicsDiscovered(CBService* service, NSError* error) {
    std::shared_ptr<PendingSlot> slot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        slot = discovery_slot_;
    }
    if (!slot) return;
    if (error != nil) {
        std::lock_guard<std::mutex> failure_lock(mutex_);
        pending_characteristics_ = 0;
        slot->Complete(kPendingDiscovery, false, FromNSString(error.localizedDescription));
        return;
    }
    if (service == nil) return;
    const std::string service_uuid = ToUuid(service.UUID);
    std::lock_guard<std::mutex> lock(mutex_);
    for (std::size_t index = 0; index < services_.size(); ++index) {
        if (services_[index].uuid != service_uuid) continue;
        services_[index].characteristics.clear();
        for (CBCharacteristic* characteristic in service.characteristics) {
            CharacteristicId id;
            id.service_uuid = service_uuid;
            id.characteristic_uuid = ToUuid(characteristic.UUID);
            services_[index].characteristics.push_back(
                apple_support::CharacteristicFromProperties(id, static_cast<std::uint32_t>(characteristic.properties)));
        }
        break;
    }
    if (pending_characteristics_ > 0) --pending_characteristics_;
    if (pending_characteristics_ == 0) slot->Complete(kPendingDiscovery, true);
}

void ApplePeripheral::OnRead(CBCharacteristic* characteristic, NSError* error) {
    if (characteristic == nil) return;
    const std::string service_uuid = characteristic.service != nil ? ToUuid(characteristic.service.UUID)
                                                                  : std::string();
    const std::string key = service_uuid + "/" + ToUuid(characteristic.UUID);
    if (characteristic.isNotifying) {
        // A notification is a data update, not a pending read reply.
        ValueCallback callback;
        std::shared_ptr<CallbackGate> gate;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const std::map<std::string, ValueCallback>::iterator notifier = notifiers_.find(key);
            if (notifier != notifiers_.end()) callback = notifier->second;
            const std::map<std::string, std::shared_ptr<CallbackGate> >::iterator found = subscriptions_.find(key);
            if (found != subscriptions_.end()) gate = found->second;
        }
        if (gate && callback && error == nil) {
            const Bytes value = FromNSData(characteristic.value);
            gate->Dispatch([callback, value]() { callback(value); });
        }
        return;
    }
    std::shared_ptr<PendingSlot> slot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        slot = value_slot_;
    }
    if (!slot) return;
    if (error != nil) {
        slot->Complete(kPendingRead, false, FromNSString(error.localizedDescription));
    } else {
        slot->Complete(kPendingRead, true, std::string(), FromNSData(characteristic.value));
    }
}

void ApplePeripheral::OnWrite(CBCharacteristic* characteristic, NSError* error) {
    (void)characteristic;
    std::shared_ptr<PendingSlot> slot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        slot = value_slot_;
    }
    if (!slot) return;
    if (error != nil) {
        slot->Complete(kPendingWrite, false, FromNSString(error.localizedDescription));
    } else {
        slot->Complete(kPendingWrite, true);
    }
}

void ApplePeripheral::OnNotify(CBCharacteristic* characteristic, NSError* error) {
    (void)characteristic;
    std::shared_ptr<PendingSlot> slot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        slot = value_slot_;
    }
    if (!slot) return;
    if (error != nil) {
        slot->Complete(kPendingSubscription, false, FromNSString(error.localizedDescription));
    } else {
        slot->Complete(kPendingSubscription, true);
    }
}

class AppleBackend final : public IBleBackend {
public:
    std::string Name() const override { return "apple"; }

    bool BluetoothAvailable(const OperationContext& context) override {
        context.Check();
        return MakeAppleAdapter()->IsPowered(context);
    }

    std::vector<AdapterPtr> Adapters(const OperationContext& context) override {
        context.Check();
        std::vector<AdapterPtr> result;
        result.push_back(MakeAppleAdapter());
        return result;
    }
};

BackendPtr CreateAppleBackend() { return std::make_shared<AppleBackend>(); }

} }  // namespace omnible::ble

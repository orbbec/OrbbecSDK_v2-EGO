#include "platform/windows/WindowsBackendInternal.h"

#include "platform/CallbackGate.h"
#include "platform/windows/MtaExecutor.h"
#include "platform/windows/WindowsHandlers.h"
#include "platform/windows/WinRtSupport.h"

#include <windows.devices.bluetooth.h>
#include <windows.devices.bluetooth.genericattributeprofile.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace omnible { namespace ble {
namespace {

namespace abi_bt = ABI::Windows::Devices::Bluetooth;
namespace abi_gatt = ABI::Windows::Devices::Bluetooth::GenericAttributeProfile;

using namespace omnible::ble::windows;
using Microsoft::WRL::ComPtr;

const std::chrono::milliseconds kDiscoverTimeout(10000);
const std::chrono::milliseconds kIoTimeout(10000);
const std::chrono::milliseconds kConnectTimeout(30000);
const int kDiscoveryAttempts = 3;
const std::chrono::milliseconds kDiscoveryRetryDelay(150);

bool GuidLess(const GUID& left, const GUID& right) {
    if (left.Data1 != right.Data1) return left.Data1 < right.Data1;
    if (left.Data2 != right.Data2) return left.Data2 < right.Data2;
    if (left.Data3 != right.Data3) return left.Data3 < right.Data3;
    return std::memcmp(left.Data4, right.Data4, sizeof(left.Data4)) < 0;
}

std::uint32_t Properties(abi_gatt::IGattCharacteristic* characteristic) {
    abi_gatt::GattCharacteristicProperties properties = abi_gatt::GattCharacteristicProperties_None;
    const HRESULT result = characteristic->get_CharacteristicProperties(&properties);
    ThrowIfFailed(result, "read characteristic properties");
    return static_cast<std::uint32_t>(properties);
}

bool Has(const std::uint32_t value, const std::uint32_t flag) { return (value & flag) != 0; }

struct ServiceEntry {
    ComPtr<abi_gatt::IGattDeviceService> service;
    ComPtr<abi_gatt::IGattDeviceService3> service3;
    ComPtr<abi_gatt::IGattSession> session;
    std::vector<ComPtr<abi_gatt::IGattCharacteristic> > characteristics;
    bool characteristics_loaded = false;
};

struct SubscriptionEntry {
    ComPtr<abi_gatt::IGattCharacteristic> characteristic;
    EventRegistrationToken token;
    std::shared_ptr<CallbackGate> gate;
};

class WindowsPeripheral final : public IBlePeripheral {
public:
    explicit WindowsPeripheral(DeviceInfo info) : info_(std::move(info)) {}
    ~WindowsPeripheral() override {
        try {
            Disconnect();
        } catch (...) {
        }
    }

    DeviceInfo Info() const override { return info_; }

    void Connect(const OperationContext& context) override {
        context.Check();
        DeadlineScope scope(context.deadline);
        // Connect is a two-step state machine. Each WinRT async operation is
        // *started* on the shared MTA thread but the wait for its completion
        // happens on this caller's thread. That is what allows several devices to
        // connect at the same time: the MTA thread only issues work and returns,
        // it never blocks on the transfer. Nested MTA access still runs inline.
        MtaExecutor::Instance().Execute([this]() {
            // Release any previous native handle before acquiring a new one, same
            // as the synchronous path, so a reconnect never leaks a device.
            CleanupNative();
            BeginConnect();
        });
        // Acquire one address type at a time. Every wait happens on this caller's
        // thread, so other devices' Begin* calls can still run on the MTA queue.
        while (true) {
            context.Check();
            const bool completed = WaitAcquireCompleted();
            MtaExecutor::Instance().Execute([this, completed]() {
                FinishAcquire();
            });
            if (acquired_device_) break;
            // No more candidates queued means every address type returned null.
            bool pending = false;
            MtaExecutor::Instance().Execute([this, &pending]() { pending = pending_acquire_ != nullptr; });
            if (!pending) break;
        }
        if (!acquired_device_)
            throw BleError(ErrorCode::DeviceNotFound, "Windows could not open the BLE device.");
        // GATT discovery runs as its own async step per cache mode and retry.
        // services_ is owned by the MTA thread, so both the empty check and the
        // finish step run there; only the wait happens on this caller's thread.
        for (int attempt = 0; attempt < kDiscoveryAttempts; ++attempt) {
            bool ready = false;
            MtaExecutor::Instance().Execute([this, attempt, &ready]() {
                if (!services_.empty()) {
                    ready = true;
                    return;
                }
                BeginServiceDiscovery(attempt);
            });
            if (ready) break;
            context.Check();
            const bool completed = WaitDiscoveryCompleted();
            MtaExecutor::Instance().Execute([this, completed, attempt]() {
                FinishServiceDiscovery(completed, attempt);
            });
        }
        context.Check();
        if (!IsConnectedUnlocked())
            throw BleError(ErrorCode::NotConnected, "Windows BLE connect completed without a connection.");
    }

    void Disconnect() override {
        // Native resources must be released even after the caller's budget
        // expired, so the queue wait itself is unbounded here.
        CleanupDeadlineScope scope;
        MtaExecutor::Instance().Execute([this]() { CleanupNative(); });
    }

    bool IsConnected() const override {
        return MtaExecutor::Instance().Execute([this]() { return IsConnectedUnlocked(); });
    }

    std::vector<ServiceInfo> Services(const OperationContext& context) override {
        context.Check();
        DeadlineScope scope(context.deadline);
        return MtaExecutor::Instance().Execute([this, &context]() {
            if (!IsConnectedUnlocked()) throw BleError(ErrorCode::NotConnected, "Windows BLE device is not connected.");
            std::vector<ServiceInfo> result;
            for (auto& item : services_) {
                ServiceInfo service;
                service.uuid = GuidToUuid(item.first);
                EnsureCharacteristicsLoaded(item.second, context);
                for (auto& characteristic : item.second.characteristics) {
                    GUID uuid = {};
                    const HRESULT uuid_result = characteristic->get_Uuid(&uuid);
                    ThrowIfFailed(uuid_result, "read characteristic UUID");
                    const std::uint32_t properties = Properties(characteristic.Get());
                    CharacteristicInfo info;
                    info.id.service_uuid = service.uuid;
                    info.id.characteristic_uuid = GuidToUuid(uuid);
                    info.can_read = Has(properties, abi_gatt::GattCharacteristicProperties_Read);
                    info.can_write_request = Has(properties, abi_gatt::GattCharacteristicProperties_Write);
                    info.can_write_command = Has(properties, abi_gatt::GattCharacteristicProperties_WriteWithoutResponse);
                    info.can_notify = Has(properties, abi_gatt::GattCharacteristicProperties_Notify);
                    info.can_indicate = Has(properties, abi_gatt::GattCharacteristicProperties_Indicate);
                    service.characteristics.push_back(info);
                }
                result.push_back(service);
            }
            return result;
        });
    }

    std::uint16_t GetMtu(const OperationContext& context) override {
        context.Check();
        DeadlineScope scope(context.deadline);
        return MtaExecutor::Instance().Execute([this]() {
            if (!IsConnectedUnlocked() || max_pdu_size_ <= 3) return static_cast<std::uint16_t>(0);
            // MaxPduSize includes the 3-byte ATT header, same meaning as the baseline.
            return static_cast<std::uint16_t>(max_pdu_size_ - 3);
        });
    }

    Bytes Read(const CharacteristicId& id, const OperationContext& context) override {
        context.Check();
        DeadlineScope scope(context.deadline);
        return MtaExecutor::Instance().Execute([this, &id]() {
            if (!IsConnectedUnlocked()) throw BleError(ErrorCode::NotConnected, "Windows BLE device is not connected.");
            ComPtr<abi_gatt::IGattCharacteristic> characteristic = FindCharacteristic(id);
            if (!characteristic) characteristic = DiscoverCharacteristic(id);
            if (!Has(Properties(characteristic.Get()), abi_gatt::GattCharacteristicProperties_Read))
                throw BleError(ErrorCode::NotSupported, "Characteristic does not support read.");

            ComPtr<ABI::Windows::Foundation::IAsyncOperation<abi_gatt::GattReadResult*> > operation;
            HRESULT result = characteristic->ReadValueWithCacheModeAsync(abi_bt::BluetoothCacheMode_Uncached,
                                                                         operation.GetAddressOf());
            ThrowIfFailed(result, "start characteristic read");
            WaitForAsync(operation.Get(), kIoTimeout);

            ComPtr<abi_gatt::IGattReadResult> read;
            result = operation->GetResults(
                read.GetAddressOf());
            ThrowIfFailed(result, "get characteristic read result");
            if (!read) throw BleError(ErrorCode::OperationFailed, "Windows returned an empty read result.");

            abi_gatt::GattCommunicationStatus status = abi_gatt::GattCommunicationStatus_Unreachable;
            result = read->get_Status(&status);
            ThrowIfFailed(result, "read characteristic read status");
            if (status != abi_gatt::GattCommunicationStatus_Success)
                throw BleError(ErrorCode::OperationFailed, "Windows characteristic read was not successful.");

            ComPtr<ABI::Windows::Storage::Streams::IBuffer> buffer;
            result = read->get_Value(buffer.GetAddressOf());
            ThrowIfFailed(result, "get characteristic read value");
            return BufferToBytes(buffer.Get());
        });
    }

    void WriteRequest(const CharacteristicId& id, const Bytes& data, const OperationContext& context) override {
        Write(id, data, context, true);
    }

    void WriteCommand(const CharacteristicId& id, const Bytes& data, const OperationContext& context) override {
        Write(id, data, context, false);
    }

    void Subscribe(const CharacteristicId& id, SubscriptionMode mode, ValueCallback callback,
                   const OperationContext& context) override {
        if (!callback) throw BleError(ErrorCode::InvalidArgument, "Notification callback is empty.");
        context.Check();
        DeadlineScope scope(context.deadline);
        MtaExecutor::Instance().Execute([this, &id, mode, callback, &context]() {
            if (!IsConnectedUnlocked()) throw BleError(ErrorCode::NotConnected, "Windows BLE device is not connected.");
            ComPtr<abi_gatt::IGattCharacteristic> characteristic = FindCharacteristic(id);
            if (!characteristic) characteristic = DiscoverCharacteristic(id);

            const std::uint32_t properties = Properties(characteristic.Get());
            const std::uint32_t required = mode == SubscriptionMode::Indication
                                               ? abi_gatt::GattCharacteristicProperties_Indicate
                                               : abi_gatt::GattCharacteristicProperties_Notify;
            if (!Has(properties, required))
                throw BleError(ErrorCode::NotSupported, "Characteristic does not support the requested subscription.");
            context.Check();

            const std::string key = Key(id);
            auto existing = subscriptions_.find(key);
            if (existing != subscriptions_.end()) {
                // Revoke before replacing, matching the baseline swap semantics.
                try {
                    existing->second.characteristic->remove_ValueChanged(existing->second.token);
                } catch (...) {
                }
                if (existing->second.gate) existing->second.gate->Close();
                subscriptions_.erase(existing);
            }

            // The platform raises ValueChanged on an arbitrary thread. Everything
            // that touches this peripheral is re-posted to the MTA thread first.
            std::shared_ptr<CallbackGate> gate = std::make_shared<CallbackGate>();
            std::weak_ptr<CallbackGate> weak_gate = gate;
            ComPtr<ValueChangedHandler> handler = Microsoft::WRL::Make<ValueChangedHandler>(
                [weak_gate, callback](abi_gatt::IGattValueChangedEventArgs* args) {
                    ComPtr<ABI::Windows::Storage::Streams::IBuffer> buffer;
                    if (FAILED(args->get_CharacteristicValue(buffer.GetAddressOf())) || !buffer) return;
                    const Bytes payload = BufferToBytes(buffer.Get());
                    std::shared_ptr<CallbackGate> locked = weak_gate.lock();
                    if (!locked) return;
                    MtaExecutor::Instance().Execute([locked, callback, payload]() {
                        locked->Dispatch([callback, payload]() { callback(payload); });
                    });
                });

            EventRegistrationToken token = {};
            HRESULT result = characteristic->add_ValueChanged(handler.Get(), &token);
            ThrowIfFailed(result, "register notification handler");

            const abi_gatt::GattClientCharacteristicConfigurationDescriptorValue config =
                mode == SubscriptionMode::Indication
                    ? abi_gatt::GattClientCharacteristicConfigurationDescriptorValue_Indicate
                    : abi_gatt::GattClientCharacteristicConfigurationDescriptorValue_Notify;
            ComPtr<ABI::Windows::Foundation::IAsyncOperation<abi_gatt::GattCommunicationStatus> > operation;
            result = characteristic->WriteClientCharacteristicConfigurationDescriptorAsync(config,
                                                                                         operation.GetAddressOf());
            try {
                ThrowIfFailed(result, "start CCCD write");
                WaitForAsync(operation.Get(), kIoTimeout);
                abi_gatt::GattCommunicationStatus status = abi_gatt::GattCommunicationStatus_Unreachable;
                result = operation->GetResults(&status);
                ThrowIfFailed(result, "write CCCD");
                if (status != abi_gatt::GattCommunicationStatus_Success)
                    throw BleError(ErrorCode::OperationFailed, "Windows CCCD write was not successful.");
            } catch (...) {
                // A failed CCCD write must not leave an orphaned event registration.
                try {
                    characteristic->remove_ValueChanged(token);
                } catch (...) {
                }
                gate->Close();
                throw;
            }

            SubscriptionEntry entry;
            entry.characteristic = characteristic;
            entry.token = token;
            entry.gate = gate;
            subscriptions_.insert(std::make_pair(key, entry));
        });
    }

    void Unsubscribe(const CharacteristicId& id) override {
        CleanupDeadlineScope scope;
        MtaExecutor::Instance().Execute([this, &id]() {
            auto found = subscriptions_.find(Key(id));
            if (found == subscriptions_.end()) return;
            std::shared_ptr<CallbackGate> gate = found->second.gate;
            if (gate) gate->Close();
            try {
                found->second.characteristic->remove_ValueChanged(found->second.token);
            } catch (...) {
            }
            try {
                ComPtr<ABI::Windows::Foundation::IAsyncOperation<abi_gatt::GattCommunicationStatus> > operation;
                const HRESULT result =
                    found->second.characteristic->WriteClientCharacteristicConfigurationDescriptorAsync(
                        abi_gatt::GattClientCharacteristicConfigurationDescriptorValue_None, operation.GetAddressOf());
                if (SUCCEEDED(result)) WaitForAsync(operation.Get(), kIoTimeout);
            } catch (...) {
            }
            subscriptions_.erase(found);
        });
    }

private:
    static std::string Key(const CharacteristicId& id) { return id.service_uuid + "|" + id.characteristic_uuid; }

    bool IsConnectedUnlocked() const {
        if (!device_) return false;
        abi_bt::BluetoothConnectionStatus status = abi_bt::BluetoothConnectionStatus_Disconnected;
        if (FAILED(device_->get_ConnectionStatus(&status))) return false;
        return status == abi_bt::BluetoothConnectionStatus_Connected;
    }

    // Windows reports "no such device" as a successfully completed operation that
    // yields a null handle. Candidates are tried in order (typed first, then the
    // remaining address types) exactly like the synchronous path, but one
    // FromBluetoothAddressAsync call per step so the MTA thread never waits.
    void BeginConnect() {
        pending_acquire_.Reset();
        pending_discovery_.Reset();
        if (acquired_device_) {
            // A previous attempt succeeded; nothing to acquire.
            return;
        }
        std::uint64_t address = 0;
        if (!TryParseAddress(info_.address, &address))
            throw BleError(ErrorCode::InvalidArgument, "Windows BLE address is invalid: " + info_.address);

        acquire_candidates_.clear();
        if (info_.address_type == AddressType::Random)
            acquire_candidates_.push_back(abi_bt::BluetoothAddressType_Random);
        else if (info_.address_type == AddressType::Public)
            acquire_candidates_.push_back(abi_bt::BluetoothAddressType_Public);
        const abi_bt::BluetoothAddressType order[2] = {abi_bt::BluetoothAddressType_Public,
                                                      abi_bt::BluetoothAddressType_Random};
        for (int index = 0; index < 2; ++index) {
            bool present = false;
            for (std::size_t existing = 0; existing < acquire_candidates_.size(); ++existing)
                if (acquire_candidates_[existing] == order[index]) present = true;
            if (!present) acquire_candidates_.push_back(order[index]);
        }
        acquire_candidates_.push_back(abi_bt::BluetoothAddressType_Unspecified);
        acquire_index_ = 0;
        acquire_address_ = address;
        StartNextAcquire();
    }

    void StartNextAcquire() {
        pending_acquire_.Reset();
        if (acquire_index_ >= acquire_candidates_.size() || device_) return;
        auto statics = ActivationFactory<abi_bt::IBluetoothLEDeviceStatics2>(
            RuntimeClass_Windows_Devices_Bluetooth_BluetoothLEDevice);
        ComPtr<ABI::Windows::Foundation::IAsyncOperation<abi_bt::BluetoothLEDevice*> > operation;
        const HRESULT result = statics->FromBluetoothAddressWithBluetoothAddressTypeAsync(
            acquire_address_, acquire_candidates_[acquire_index_], operation.GetAddressOf());
        ThrowIfFailed(result, "start BluetoothLEDevice acquisition");
        pending_acquire_ = operation;
    }

    // Runs on the MTA thread after the current acquisition completes (or fails).
    // A completed-but-null device means "not this address type"; the next
    // candidate is started until the list is exhausted.
    void FinishAcquire() {
        ComPtr<abi_bt::IBluetoothLEDevice> device;
        ComPtr<ABI::Windows::Foundation::IAsyncOperation<abi_bt::BluetoothLEDevice*> > operation = pending_acquire_;
        if (operation) {
            const HRESULT result = operation->GetResults(device.GetAddressOf());
            if (SUCCEEDED(result) && device) {
                abi_bt::BluetoothAddressType actual = abi_bt::BluetoothAddressType_Unspecified;
                ComPtr<abi_bt::IBluetoothLEDevice2> device2;
                if (SUCCEEDED(device.As(&device2)) && device2 &&
                    SUCCEEDED(device2->get_BluetoothAddressType(&actual)) &&
                    actual != abi_bt::BluetoothAddressType_Unspecified)
                    info_.address_type = actual == abi_bt::BluetoothAddressType_Random ? AddressType::Random
                                                                                      : AddressType::Public;
                device_ = device;
                acquired_device_ = true;
            }
        }
        pending_acquire_.Reset();
        ++acquire_index_;
        acquired_device_ = static_cast<bool>(device_);
        if (!acquired_device_) StartNextAcquire();
    }

    // Starts one GATT discovery attempt on a cache mode. Called on the MTA thread.
    void BeginServiceDiscovery(int attempt) {
        pending_discovery_.Reset();
        if (!device_ || !services_.empty()) return;
        ComPtr<abi_bt::IBluetoothLEDevice3> device3;
        const HRESULT query = device_.As(&device3);
        ThrowIfFailed(query, "query BluetoothLEDevice3");
        if (!device3) throw BleError(ErrorCode::NotSupported, "Windows GATT service discovery is unavailable.");
        // The cached tree is good enough for the stress workload, so it runs
        // first and a successful result ends discovery. Uncached stays only as a
        // fallback for the rare stale-cache case.
        const abi_bt::BluetoothCacheMode mode =
            (attempt == 0) ? abi_bt::BluetoothCacheMode_Cached : abi_bt::BluetoothCacheMode_Uncached;
        ComPtr<ABI::Windows::Foundation::IAsyncOperation<abi_gatt::GattDeviceServicesResult*> > operation;
        const HRESULT result = device3->GetGattServicesWithCacheModeAsync(mode, operation.GetAddressOf());
        if (FAILED(result)) return;
        pending_discovery_ = operation;
    }

    // Runs on the MTA thread; stores the service tree when the attempt succeeded.
    void FinishServiceDiscovery(bool completed, int attempt) {
        ComPtr<ABI::Windows::Foundation::IAsyncOperation<abi_gatt::GattDeviceServicesResult*> > operation = pending_discovery_;
        if (completed && operation) {
            ComPtr<abi_gatt::IGattDeviceServicesResult> services_result;
            const HRESULT result = operation->GetResults(services_result.GetAddressOf());
            if (SUCCEEDED(result) && services_result) {
                abi_gatt::GattCommunicationStatus status = abi_gatt::GattCommunicationStatus_Unreachable;
                if (SUCCEEDED(services_result->get_Status(&status)) &&
                    status == abi_gatt::GattCommunicationStatus_Success) {
                    ComPtr<ABI::Windows::Foundation::Collections::IVectorView<abi_gatt::GattDeviceService*> > services;
                    unsigned int size = 0;
                    if (SUCCEEDED(services_result->get_Services(services.GetAddressOf())) && services &&
                        SUCCEEDED(services->get_Size(&size)) && size != 0) {
                        StoreServices(services.Get(), size);
                    }
                }
            }
        }
        pending_discovery_.Reset();
        (void)attempt;
    }

    // Waits on the caller's thread for the pending WinRT operation. The MTA
    // thread is free to start other devices' operations while this one blocks.
    // This is the concurrency primitive: the typed ComPtr is snapshotted under a
    // short MTA hop (no transfer time inside the queue), then awaited here.
    bool WaitAcquireCompleted() {
        ComPtr<ABI::Windows::Foundation::IAsyncOperation<abi_bt::BluetoothLEDevice*> > operation;
        MtaExecutor::Instance().Execute([this, &operation]() { operation = pending_acquire_; });
        if (!operation) return false;
        return detail::AwaitAsyncOperation(operation.Get(), kConnectTimeout);
    }

    bool WaitDiscoveryCompleted() {
        ComPtr<ABI::Windows::Foundation::IAsyncOperation<abi_gatt::GattDeviceServicesResult*> > operation;
        MtaExecutor::Instance().Execute([this, &operation]() { operation = pending_discovery_; });
        if (!operation) return false;
        return detail::AwaitAsyncOperation(operation.Get(), kDiscoverTimeout);
    }

    // Synchronous re-discovery for the per-characteristic fast path. It runs only
    // on the MTA thread while a read/write is already in flight for this single
    // device, so blocking here does not serialize other devices' connects.
    void DiscoverServices(bool force_uncached) {
        if (!device_) throw BleError(ErrorCode::NotConnected, "Windows BLE device is not acquired.");
        ComPtr<abi_bt::IBluetoothLEDevice3> device3;
        ThrowIfFailed(device_.As(&device3), "query BluetoothLEDevice3");
        if (!device3) throw BleError(ErrorCode::NotSupported, "Windows GATT service discovery is unavailable.");

        // Same ordering as the async connect path: the cached tree runs first and
        // ends discovery, and Uncached is kept as the stale-cache fallback.
        const abi_bt::BluetoothCacheMode primary =
            force_uncached ? abi_bt::BluetoothCacheMode_Uncached : abi_bt::BluetoothCacheMode_Cached;
        HRESULT last = E_FAIL;
        for (int attempt = 0; attempt < kDiscoveryAttempts; ++attempt) {
            for (int index = 0; index < ((attempt == 0) ? 1 : 2); ++index) {
                const abi_bt::BluetoothCacheMode mode =
                    (index == 0) ? primary : abi_bt::BluetoothCacheMode_Uncached;
                ComPtr<ABI::Windows::Foundation::IAsyncOperation<abi_gatt::GattDeviceServicesResult*> > operation;
                last = device3->GetGattServicesWithCacheModeAsync(mode, operation.GetAddressOf());
                if (FAILED(last)) continue;
                try {
                    WaitForAsync(operation.Get(), kDiscoverTimeout);
                } catch (const BleError& error) {
                    if (error.code() == ErrorCode::Timeout) throw;
                    continue;
                }
                ComPtr<abi_gatt::IGattDeviceServicesResult> services_result;
                last = operation->GetResults(services_result.GetAddressOf());
                if (FAILED(last) || !services_result) continue;
                abi_gatt::GattCommunicationStatus status = abi_gatt::GattCommunicationStatus_Unreachable;
                if (FAILED(services_result->get_Status(&status)) ||
                    status != abi_gatt::GattCommunicationStatus_Success)
                    continue;
                ComPtr<ABI::Windows::Foundation::Collections::IVectorView<abi_gatt::GattDeviceService*> > services;
                if (FAILED(services_result->get_Services(services.GetAddressOf())) || !services) continue;
                unsigned int size = 0;
                if (FAILED(services->get_Size(&size)) || size == 0) continue;
                StoreServices(services.Get(), size);
                if (!services_.empty()) return;
            }
            if (attempt + 1 < kDiscoveryAttempts) ::Sleep(static_cast<DWORD>(kDiscoveryRetryDelay.count()));
        }
        ThrowIfFailed(last, "discover GATT services");
        throw BleError(ErrorCode::OperationFailed, "Windows returned no GATT services for the BLE device.");
    }
    void StoreServices(ABI::Windows::Foundation::Collections::IVectorView<abi_gatt::GattDeviceService*>* services,
                       unsigned int size) {
        services_.clear();
        max_pdu_size_ = 0;
        for (unsigned int index = 0; index < size; ++index) {
            ComPtr<abi_gatt::IGattDeviceService> service;
            if (FAILED(services->GetAt(index, service.GetAddressOf())) || !service) continue;

            GUID uuid = {};
            if (FAILED(service->get_Uuid(&uuid))) continue;

            ServiceEntry entry;
            entry.service = service;
            ComPtr<abi_gatt::IGattDeviceService3> service3;
            if (SUCCEEDED(service.As(&service3)) && service3) {
                entry.service3 = service3;
                ComPtr<abi_gatt::IGattSession> session;
                if (SUCCEEDED(service3->get_Session(session.GetAddressOf())) && session) {
                    entry.session = session;
                    boolean can_maintain = FALSE;
                    if (SUCCEEDED(session->get_CanMaintainConnection(&can_maintain)) && can_maintain)
                        session->put_MaintainConnection(TRUE);
                    UINT16 pdu = 0;
                    if (SUCCEEDED(session->get_MaxPduSize(&pdu)) && pdu > max_pdu_size_) max_pdu_size_ = pdu;
                }
            }
            services_.insert(std::make_pair(uuid, entry));
        }
    }

    void EnsureCharacteristicsLoaded(ServiceEntry& entry, const OperationContext& context) {
        if (entry.characteristics_loaded) return;
        if (!entry.service3) throw BleError(ErrorCode::NotSupported, "Windows GATT service3 is unavailable.");

        const abi_bt::BluetoothCacheMode modes[2] = {abi_bt::BluetoothCacheMode_Cached,
                                                    abi_bt::BluetoothCacheMode_Uncached};
        for (int index = 0; index < 2; ++index) {
            context.Check();
            ComPtr<ABI::Windows::Foundation::IAsyncOperation<abi_gatt::GattCharacteristicsResult*> > operation;
            HRESULT result =
                entry.service3->GetCharacteristicsWithCacheModeAsync(modes[index], operation.GetAddressOf());
            if (FAILED(result)) continue;
            try {
                WaitForAsync(operation.Get(), kDiscoverTimeout);
            } catch (const BleError& error) {
                if (error.code() == ErrorCode::Timeout) throw;
                continue;
            }

            ComPtr<abi_gatt::IGattCharacteristicsResult> characteristics_result;
            result = operation->GetResults(
                characteristics_result.GetAddressOf());
            if (FAILED(result) || !characteristics_result) continue;

            abi_gatt::GattCommunicationStatus status = abi_gatt::GattCommunicationStatus_Unreachable;
            if (FAILED(characteristics_result->get_Status(&status)) ||
                status != abi_gatt::GattCommunicationStatus_Success)
                continue;

            ComPtr<ABI::Windows::Foundation::Collections::IVectorView<abi_gatt::GattCharacteristic*> > list;
            if (FAILED(characteristics_result->get_Characteristics(list.GetAddressOf())) || !list) continue;

            unsigned int size = 0;
            if (FAILED(list->get_Size(&size)) || size == 0) continue;

            entry.characteristics.clear();
            for (unsigned int item = 0; item < size; ++item) {
                ComPtr<abi_gatt::IGattCharacteristic> characteristic;
                if (SUCCEEDED(list->GetAt(item, characteristic.GetAddressOf())) && characteristic)
                    entry.characteristics.push_back(characteristic);
            }
            if (!entry.characteristics.empty()) {
                entry.characteristics_loaded = true;
                return;
            }
        }
    }

    ComPtr<abi_gatt::IGattCharacteristic> FindCharacteristic(const CharacteristicId& id) const {
        const GUID service_uuid = UuidToGuid(id.service_uuid);
        auto service = services_.find(service_uuid);
        if (service == services_.end() || !service->second.characteristics_loaded) return nullptr;

        const GUID characteristic_uuid = UuidToGuid(id.characteristic_uuid);
        for (auto& characteristic : service->second.characteristics) {
            GUID uuid = {};
            if (SUCCEEDED(characteristic->get_Uuid(&uuid)) && IsEqualGUID(uuid, characteristic_uuid))
                return characteristic;
        }
        return nullptr;
    }

    ComPtr<abi_gatt::IGattCharacteristic> DiscoverCharacteristic(const CharacteristicId& id) {
        OperationContext context;
        context.deadline = CurrentDeadline();
        const GUID service_uuid = UuidToGuid(id.service_uuid);
        auto service = services_.find(service_uuid);
        if (service == services_.end()) {
            // A service can appear after the device finishes bonding; refresh the
            // tree once before reporting DEVICE_NOT_FOUND.
            DiscoverServices(true);
            service = services_.find(service_uuid);
        }
        if (service == services_.end())
            throw BleError(ErrorCode::DeviceNotFound, "Windows service was not found: " + id.service_uuid);

        service->second.characteristics_loaded = false;
        EnsureCharacteristicsLoaded(service->second, context);
        ComPtr<abi_gatt::IGattCharacteristic> characteristic = FindCharacteristic(id);
        if (!characteristic)
            throw BleError(ErrorCode::DeviceNotFound, "Windows characteristic was not found: " + id.characteristic_uuid);
        return characteristic;
    }

    void Write(const CharacteristicId& id, const Bytes& data, const OperationContext& context, bool with_response) {
        context.Check();
        DeadlineScope scope(context.deadline);
        MtaExecutor::Instance().Execute([this, &id, &data, with_response]() {
            if (!IsConnectedUnlocked()) throw BleError(ErrorCode::NotConnected, "Windows BLE device is not connected.");
            ComPtr<abi_gatt::IGattCharacteristic> characteristic = FindCharacteristic(id);
            if (!characteristic) characteristic = DiscoverCharacteristic(id);

            const std::uint32_t properties = Properties(characteristic.Get());
            const std::uint32_t required = with_response ? abi_gatt::GattCharacteristicProperties_Write
                                                         : abi_gatt::GattCharacteristicProperties_WriteWithoutResponse;
            if (!Has(properties, required))
                throw BleError(ErrorCode::NotSupported, "Characteristic does not support the requested write.");

            ComPtr<ABI::Windows::Storage::Streams::IBuffer> buffer = BytesToBuffer(data);
            ComPtr<ABI::Windows::Foundation::IAsyncOperation<abi_gatt::GattCommunicationStatus> > operation;
            const abi_gatt::GattWriteOption option = with_response ? abi_gatt::GattWriteOption_WriteWithResponse
                                                                  : abi_gatt::GattWriteOption_WriteWithoutResponse;
            HRESULT result = characteristic->WriteValueWithOptionAsync(buffer.Get(), option, operation.GetAddressOf());
            ThrowIfFailed(result, "start characteristic write");
            WaitForAsync(operation.Get(), kIoTimeout);

            abi_gatt::GattCommunicationStatus status = abi_gatt::GattCommunicationStatus_Unreachable;
            result = operation->GetResults(&status);
            ThrowIfFailed(result, "get characteristic write result");
            if (status != abi_gatt::GattCommunicationStatus_Success)
                throw BleError(ErrorCode::OperationFailed, "Windows characteristic write was not successful.");
        });
    }

    void CleanupNative() {
        for (auto& item : subscriptions_) {
            if (item.second.gate) item.second.gate->Close();
            try {
                item.second.characteristic->remove_ValueChanged(item.second.token);
            } catch (...) {
            }
        }
        subscriptions_.clear();

        for (auto& item : services_) {
            if (!item.second.session) continue;
            try {
                boolean can_maintain = FALSE;
                if (SUCCEEDED(item.second.session->get_CanMaintainConnection(&can_maintain)) && can_maintain)
                    item.second.session->put_MaintainConnection(FALSE);
            } catch (...) {
            }
        }
        services_.clear();
        max_pdu_size_ = 0;
        device_.Reset();
        // Drop any in-flight attempt so a stale completion cannot resurrect a
        // handle that Disconnect() just closed.
        pending_acquire_.Reset();
        pending_discovery_.Reset();
        acquired_device_ = false;
        acquire_candidates_.clear();
        acquire_index_ = 0;
    }

    DeviceInfo info_;
    ComPtr<abi_bt::IBluetoothLEDevice> device_;
    std::map<GUID, ServiceEntry, bool (*)(const GUID&, const GUID&)> services_{&GuidLess};
    std::map<std::string, SubscriptionEntry> subscriptions_;
    std::uint16_t max_pdu_size_ = 0;
    // Connect state machine. Only touched on the MTA thread except the typed
    // pointers, which are snapshotted under a short MTA hop before waiting.
    ComPtr<ABI::Windows::Foundation::IAsyncOperation<abi_bt::BluetoothLEDevice*> > pending_acquire_;
    ComPtr<ABI::Windows::Foundation::IAsyncOperation<abi_gatt::GattDeviceServicesResult*> > pending_discovery_;
    bool acquired_device_ = false;
    std::uint64_t acquire_address_ = 0;
    std::vector<abi_bt::BluetoothAddressType> acquire_candidates_;
    std::size_t acquire_index_ = 0;
};

}  // namespace

PeripheralPtr CreateWindowsPeripheral(const DeviceInfo& info) { return std::make_shared<WindowsPeripheral>(info); }

} }  // namespace omnible::ble
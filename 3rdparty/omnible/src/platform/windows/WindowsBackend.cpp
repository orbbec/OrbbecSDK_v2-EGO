#include "platform/windows/WindowsBackend.h"

#include "platform/CallbackGate.h"
#include "platform/windows/MtaExecutor.h"
#include "platform/windows/WindowsBackendInternal.h"
#include "platform/windows/WindowsHandlers.h"
#include "platform/windows/WinRtSupport.h"

#include <windows.devices.bluetooth.h>
#include <windows.devices.bluetooth.advertisement.h>
#include <windows.devices.enumeration.h>
#include <windows.devices.radios.h>

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace omnible { namespace ble {
namespace {

namespace abi_bt = ABI::Windows::Devices::Bluetooth;
namespace abi_adv = ABI::Windows::Devices::Bluetooth::Advertisement;
namespace abi_radios = ABI::Windows::Devices::Radios;

using namespace omnible::ble::windows;
using Microsoft::WRL::ComPtr;

const std::chrono::milliseconds kRadioTimeout(5000);

ComPtr<abi_bt::IBluetoothAdapter> DefaultAdapter() {
    auto statics = ActivationFactory<abi_bt::IBluetoothAdapterStatics>(
        RuntimeClass_Windows_Devices_Bluetooth_BluetoothAdapter);
    ComPtr<ABI::Windows::Foundation::IAsyncOperation<abi_bt::BluetoothAdapter*> > operation;
    const HRESULT result = statics->GetDefaultAsync(operation.GetAddressOf());
    if (FAILED(result)) return nullptr;
    try {
        WaitForAsync(operation.Get(), kRadioTimeout);
    } catch (...) {
        return nullptr;
    }
    ComPtr<abi_bt::IBluetoothAdapter> adapter;
    if (FAILED(operation->GetResults(
            adapter.GetAddressOf())))
        return nullptr;
    return adapter;
}

// Reads the advertisement metadata while the event args are still valid. The
// handler is invoked from an MTA thread, so COM access here is safe.
bool ReadAdvertisement(abi_adv::IBluetoothLEAdvertisementReceivedEventArgs* args, DeviceInfo* info) {
    if (!args || !info) return false;
    std::uint64_t address = 0;
    if (FAILED(args->get_BluetoothAddress(&address)) || address == 0) return false;

    INT16 rssi = 0;
    if (FAILED(args->get_RawSignalStrengthInDBm(&rssi))) return false;

    abi_adv::BluetoothLEAdvertisementType type = abi_adv::BluetoothLEAdvertisementType_ScanResponse;
    if (FAILED(args->get_AdvertisementType(&type))) return false;

    std::string name;
    ComPtr<abi_adv::IBluetoothLEAdvertisement> advertisement;
    if (SUCCEEDED(args->get_Advertisement(advertisement.GetAddressOf())) && advertisement) {
        Microsoft::WRL::Wrappers::HString local_name;
        if (SUCCEEDED(advertisement->get_LocalName(local_name.GetAddressOf())))
            name = ToUtf8(local_name.Get());
    }

    info->id = AddressToString(address);
    info->address = info->id;
    info->name = name;
    info->rssi = static_cast<std::int16_t>(rssi);
    info->address_type = AddressType::Unknown;
    // A resolvable private address cannot be opened with the address-only
    // overload; the caller needs the advertised type to build the right handle.
    ComPtr<abi_adv::IBluetoothLEAdvertisementReceivedEventArgs2> args2;
    if (SUCCEEDED(args->QueryInterface(IID_PPV_ARGS(&args2))) && args2) {
        abi_bt::BluetoothAddressType address_type = abi_bt::BluetoothAddressType_Unspecified;
        if (SUCCEEDED(args2->get_BluetoothAddressType(&address_type))) {
            if (address_type == abi_bt::BluetoothAddressType_Public) info->address_type = AddressType::Public;
            else if (address_type == abi_bt::BluetoothAddressType_Random) info->address_type = AddressType::Random;
        }
    }
    info->connectable = type == abi_adv::BluetoothLEAdvertisementType_ConnectableUndirected ||
                        type == abi_adv::BluetoothLEAdvertisementType_ConnectableDirected;
    return true;
}

class WindowsAdapter final : public IBleAdapter {
public:
    WindowsAdapter() = default;
    ~WindowsAdapter() override {
        try {
            StopScan();
        } catch (...) {
        }
    }

    AdapterInfo Info() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return info_;
    }

    void SetInfo(const AdapterInfo& info) {
        std::lock_guard<std::mutex> lock(mutex_);
        info_ = info;
    }

    bool IsPowered(const OperationContext& context) override {
        context.Check();
        DeadlineScope scope(context.deadline);
        return MtaExecutor::Instance().Execute([]() {
            ComPtr<abi_bt::IBluetoothAdapter> adapter = DefaultAdapter();
            if (!adapter) return false;
            ComPtr<abi_radios::IRadio> radio;
            ComPtr<ABI::Windows::Foundation::IAsyncOperation<abi_radios::Radio*> > operation;
            const HRESULT result = adapter->GetRadioAsync(operation.GetAddressOf());
            if (FAILED(result)) return false;
            try {
                WaitForAsync(operation.Get(), kRadioTimeout);
            } catch (...) {
                return false;
            }
            if (FAILED(operation->GetResults(
                    radio.GetAddressOf())) ||
                !radio)
                return false;
            abi_radios::RadioState state = abi_radios::RadioState_Unknown;
            if (FAILED(radio->get_State(&state))) return false;
            return state == abi_radios::RadioState_On;
        });
    }

    void StartScan(ScanCallback callback, const OperationContext& context) override {
        if (!callback) throw BleError(ErrorCode::InvalidArgument, "Scan callback is empty.");
        context.Check();
        DeadlineScope scope(context.deadline);
        MtaExecutor::Instance().Execute([this, callback]() {
            std::shared_ptr<CallbackGate> gate;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (watcher_) throw BleError(ErrorCode::Busy, "This Windows adapter already owns a scan.");
                results_.clear();
                order_.clear();
                gate = std::make_shared<CallbackGate>();
                gate_ = gate;
            }

            ComPtr<abi_adv::IBluetoothLEAdvertisementWatcher> watcher =
                ActivateInstance<abi_adv::IBluetoothLEAdvertisementWatcher>(
                    RuntimeClass_Windows_Devices_Bluetooth_Advertisement_BluetoothLEAdvertisementWatcher);
            HRESULT result = watcher->put_ScanningMode(abi_adv::BluetoothLEScanningMode_Active);
            ThrowIfFailed(result, "set advertisement scanning mode");

            ComPtr<AdvertisementHandler> received = Microsoft::WRL::Make<AdvertisementHandler>(
                [this, gate, callback](abi_adv::IBluetoothLEAdvertisementReceivedEventArgs* args) {
                    DeviceInfo info;
                    if (!ReadAdvertisement(args, &info)) return;
                    const bool is_new = Record(info);
                    gate->Dispatch([callback, info, is_new]() {
                        callback(info, PeripheralPtr(), is_new ? ScanEvent::Found : ScanEvent::Updated);
                    });
                });
            ComPtr<WatcherStoppedHandler> stopped =
                Microsoft::WRL::Make<WatcherStoppedHandler>([this, gate]() {

                    gate->Close();
                    std::lock_guard<std::mutex> lock(mutex_);
                    watcher_.Reset();
                    received_handler_.Reset();
                    stopped_handler_.Reset();
                    received_token_ = EventRegistrationToken{};
                    stopped_token_ = EventRegistrationToken{};
                });

            EventRegistrationToken received_token = {};
            result = watcher->add_Received(received.Get(), &received_token);
            if (FAILED(result)) {
                gate->Close();
                std::lock_guard<std::mutex> lock(mutex_);
                gate_.reset();
                ThrowIfFailed(result, "register advertisement handler");
            }
            EventRegistrationToken stopped_token = {};
            result = watcher->add_Stopped(stopped.Get(), &stopped_token);
            if (FAILED(result)) {
                watcher->remove_Received(received_token);
                gate->Close();
                std::lock_guard<std::mutex> lock(mutex_);
                gate_.reset();
                ThrowIfFailed(result, "register advertisement stopped handler");
            }

            {
                std::lock_guard<std::mutex> lock(mutex_);
                watcher_ = watcher;
                received_handler_ = received;
                stopped_handler_ = stopped;
                received_token_ = received_token;
                stopped_token_ = stopped_token;
            }

            result = watcher->Start();
            if (FAILED(result)) {
                StopScanLocked();
                ThrowIfFailed(result, "start advertisement watcher");
            }
        });
    }

    void StopScan() override { StopScanLocked(); }

    bool IsScanning() const override {
        ComPtr<abi_adv::IBluetoothLEAdvertisementWatcher> watcher;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            watcher = watcher_;
        }
        if (!watcher) return false;
        // The watcher is apartment affine: read its state on the owning MTA thread.
        return MtaExecutor::Instance().Execute([&watcher]() {
            abi_adv::BluetoothLEAdvertisementWatcherStatus status =
                abi_adv::BluetoothLEAdvertisementWatcherStatus_Created;
            if (FAILED(watcher->get_Status(&status))) return false;
            return status == abi_adv::BluetoothLEAdvertisementWatcherStatus_Started ||
                   status == abi_adv::BluetoothLEAdvertisementWatcherStatus_Stopping;
        });
    }

    std::vector<PeripheralPtr> ScanResults(const OperationContext& context) override {
        context.Check();
        std::vector<DeviceInfo> snapshot;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto& key : order_) {
                auto found = results_.find(key);
                if (found != results_.end()) snapshot.push_back(found->second);
            }
        }
        std::vector<PeripheralPtr> peripherals;
        peripherals.reserve(snapshot.size());
        for (auto& info : snapshot) peripherals.push_back(CreateWindowsPeripheral(info));
        return peripherals;
    }

private:
    // Revokes callbacks and drains in-flight dispatch even when the native stop
    // fails, then releases the watcher on the owning MTA thread.
    void StopScanLocked() {
        std::shared_ptr<CallbackGate> gate;
        ComPtr<abi_adv::IBluetoothLEAdvertisementWatcher> watcher;
        ComPtr<AdvertisementHandler> received;
        ComPtr<WatcherStoppedHandler> stopped;
        EventRegistrationToken received_token = {};
        EventRegistrationToken stopped_token = {};
        {
            std::lock_guard<std::mutex> lock(mutex_);
            gate = gate_;
            gate_.reset();
            watcher = watcher_;
            received = received_handler_;
            stopped = stopped_handler_;
            received_token = received_token_;
            stopped_token = stopped_token_;
            watcher_.Reset();
            received_handler_.Reset();
            stopped_handler_.Reset();
            received_token_ = EventRegistrationToken{};
            stopped_token_ = EventRegistrationToken{};
        }

        if (gate) gate->Close();
        if (!watcher) return;

        CleanupDeadlineScope scope;
        MtaExecutor::Instance().Execute([watcher, received_token, stopped_token]() {
            if (received_token.value != 0) {
                try {
                    watcher->remove_Received(received_token);
                } catch (...) {
                }
            }
            if (stopped_token.value != 0) {
                try {
                    watcher->remove_Stopped(stopped_token);
                } catch (...) {
                }
            }
            try {
                watcher->Stop();
            } catch (...) {
            }
        });
    }

    // Returns true when the address was not part of the previous snapshot.
    bool Record(const DeviceInfo& info) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto found = results_.find(info.address);
        if (found == results_.end()) {
            results_.insert(std::make_pair(info.address, info));
            order_.push_back(info.address);
            return true;
        }
        DeviceInfo merged = info;
        if (merged.name.empty()) merged.name = found->second.name;
        // Windows can deliver the scan response before the connectable
        // advertisement, so connectability is retained once observed.
        merged.connectable = merged.connectable || found->second.connectable;
        found->second = merged;
        return false;
    }

    mutable std::mutex mutex_;
    AdapterInfo info_{"windows", "Bluetooth adapter", ""};
    std::map<std::string, DeviceInfo> results_;
    std::vector<std::string> order_;
    std::shared_ptr<CallbackGate> gate_;
    ComPtr<abi_adv::IBluetoothLEAdvertisementWatcher> watcher_;
    ComPtr<AdvertisementHandler> received_handler_;
    ComPtr<WatcherStoppedHandler> stopped_handler_;
    EventRegistrationToken received_token_{};
    EventRegistrationToken stopped_token_{};
};

std::string AdapterDisplayName(abi_bt::IBluetoothAdapter* adapter) {
    Microsoft::WRL::Wrappers::HString id;
    if (FAILED(adapter->get_DeviceId(id.GetAddressOf()))) return std::string();
    const std::string device_id = ToUtf8(id.Get());
    if (device_id.empty()) return std::string();

    auto statics = ActivationFactory<ABI::Windows::Devices::Enumeration::IDeviceInformationStatics>(
        RuntimeClass_Windows_Devices_Enumeration_DeviceInformation);
    ComPtr<ABI::Windows::Foundation::IAsyncOperation<ABI::Windows::Devices::Enumeration::DeviceInformation*> >
        operation;
    Microsoft::WRL::Wrappers::HString hstring = ToHString(device_id);
    HRESULT result = statics->CreateFromIdAsync(hstring.Get(), operation.GetAddressOf());
    if (FAILED(result)) return std::string();
    try {
        WaitForAsync(operation.Get(), kRadioTimeout);
    } catch (...) {
        return std::string();
    }
    ComPtr<ABI::Windows::Devices::Enumeration::IDeviceInformation> info;
    result = operation->GetResults(info.GetAddressOf());
    if (FAILED(result) || !info) return std::string();
    Microsoft::WRL::Wrappers::HString name;
    if (FAILED(info->get_Name(name.GetAddressOf()))) return std::string();
    return ToUtf8(name.Get());
}

class WindowsBackend final : public IBleBackend {
public:
    std::string Name() const override { return "windows"; }

    bool BluetoothAvailable(const OperationContext& context) override {
        context.Check();
        DeadlineScope scope(context.deadline);
        return MtaExecutor::Instance().Execute([]() {
            auto statics = ActivationFactory<abi_radios::IRadioStatics>(RuntimeClass_Windows_Devices_Radios_Radio);
            typedef ABI::Windows::Foundation::Collections::IVectorView<abi_radios::Radio*> RadioView;
            ComPtr<ABI::Windows::Foundation::IAsyncOperation<RadioView*> > operation;
            HRESULT result = statics->GetRadiosAsync(operation.GetAddressOf());
            ThrowIfFailed(result, "enumerate Bluetooth radios");
            WaitForAsync(operation.Get(), kRadioTimeout);

            ComPtr<RadioView> radios;
            result = operation->GetResults(radios.GetAddressOf());
            ThrowIfFailed(result, "get Bluetooth radios");
            if (!radios) return false;

            unsigned int size = 0;
            if (FAILED(radios->get_Size(&size))) return false;
            for (unsigned int index = 0; index < size; ++index) {
                ComPtr<abi_radios::IRadio> radio;
                if (FAILED(radios->GetAt(index, radio.GetAddressOf())) || !radio) continue;
                abi_radios::RadioKind kind = abi_radios::RadioKind_Other;
                if (FAILED(radio->get_Kind(&kind)) || kind != abi_radios::RadioKind_Bluetooth) continue;
                abi_radios::RadioState state = abi_radios::RadioState_Unknown;
                if (FAILED(radio->get_State(&state))) continue;
                if (state == abi_radios::RadioState_On) return true;
            }
            return false;
        });
    }

    std::vector<AdapterPtr> Adapters(const OperationContext& context) override {
        context.Check();
        DeadlineScope scope(context.deadline);
        return MtaExecutor::Instance().Execute([]() {
            std::vector<AdapterPtr> adapters;
            ComPtr<abi_bt::IBluetoothAdapter> adapter = DefaultAdapter();
            if (!adapter) return adapters;

            AdapterInfo info;
            info.id = "windows";
            info.name = "Bluetooth adapter";
            UINT64 address = 0;
            if (SUCCEEDED(adapter->get_BluetoothAddress(&address)) && address != 0)
                info.address = AddressToString(address);
            if (!info.address.empty()) info.id = info.address;
            const std::string name = AdapterDisplayName(adapter.Get());
            if (!name.empty()) info.name = name;

            std::shared_ptr<WindowsAdapter> instance = std::make_shared<WindowsAdapter>();
            instance->SetInfo(info);
            adapters.push_back(instance);
            return adapters;
        });
    }
};

}  // namespace

BackendPtr CreateWindowsBackend() { return std::make_shared<WindowsBackend>(); }

} }  // namespace omnible::ble
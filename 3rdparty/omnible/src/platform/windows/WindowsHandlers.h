#pragma once

// Language level: C++11. Event handlers shared by the Windows backend translation
// units. They derive from WRL RuntimeClass so no C++/WinRT projection is needed.

#include "platform/windows/WinRtSupport.h"

#include <windows.devices.bluetooth.advertisement.h>
#include <windows.devices.bluetooth.genericattributeprofile.h>
#include <wrl/implements.h>

#include <functional>

namespace omnible { namespace ble { namespace windows {

namespace abi_adv = ABI::Windows::Devices::Bluetooth::Advertisement;
namespace abi_gatt = ABI::Windows::Devices::Bluetooth::GenericAttributeProfile;

class AdvertisementHandler final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          ABI::Windows::Foundation::ITypedEventHandler<
              abi_adv::BluetoothLEAdvertisementWatcher*, abi_adv::BluetoothLEAdvertisementReceivedEventArgs*> > {
public:
    explicit AdvertisementHandler(std::function<void(abi_adv::IBluetoothLEAdvertisementReceivedEventArgs*)> sink)
        : sink_(std::move(sink)) {}

    HRESULT STDMETHODCALLTYPE Invoke(abi_adv::IBluetoothLEAdvertisementWatcher*,
                                     abi_adv::IBluetoothLEAdvertisementReceivedEventArgs* args) override {
        if (!args) return S_OK;
        try {
            sink_(args);
        } catch (...) {
            // A platform callback must never unwind through the BLE stack.
        }
        return S_OK;
    }

private:
    std::function<void(abi_adv::IBluetoothLEAdvertisementReceivedEventArgs*)> sink_;
};

class WatcherStoppedHandler final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          ABI::Windows::Foundation::ITypedEventHandler<
              abi_adv::BluetoothLEAdvertisementWatcher*, abi_adv::BluetoothLEAdvertisementWatcherStoppedEventArgs*> > {
public:
    explicit WatcherStoppedHandler(std::function<void()> sink) : sink_(std::move(sink)) {}

    HRESULT STDMETHODCALLTYPE Invoke(abi_adv::IBluetoothLEAdvertisementWatcher*,
                                     abi_adv::IBluetoothLEAdvertisementWatcherStoppedEventArgs*) override {
        try {
            sink_();
        } catch (...) {
        }
        return S_OK;
    }

private:
    std::function<void()> sink_;
};

class ValueChangedHandler final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          ABI::Windows::Foundation::ITypedEventHandler<
              abi_gatt::GattCharacteristic*, abi_gatt::GattValueChangedEventArgs*> > {
public:
    explicit ValueChangedHandler(std::function<void(abi_gatt::IGattValueChangedEventArgs*)> sink)
        : sink_(std::move(sink)) {}

    HRESULT STDMETHODCALLTYPE Invoke(abi_gatt::IGattCharacteristic*,
                                     abi_gatt::IGattValueChangedEventArgs* args) override {
        if (!args) return S_OK;
        try {
            sink_(args);
        } catch (...) {
        }
        return S_OK;
    }

private:
    std::function<void(abi_gatt::IGattValueChangedEventArgs*)> sink_;
};

} } }  // namespace omnible::ble::windows
#pragma once

#include <orbble/Exceptions.h>
#include <orbble/Peripheral.h>
#include <orbble/Types.h>

#include "AdapterBase.h"
#include "AdapterBaseTypes.h"

#include <kvn_safe_callback.hpp>

#include "winrt/Windows.Devices.Bluetooth.Advertisement.h"
#include "winrt/Windows.Devices.Bluetooth.h"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <string>
#include <vector>

using namespace winrt::Windows;
using namespace winrt::Windows::Devices;
using namespace winrt::Windows::Devices::Bluetooth;
using namespace winrt::Windows::Devices::Radios;

namespace OrbBle {

class PeripheralWindows;
class PeripheralBase;

class AdapterWindows : public AdapterBase {
  public:
    AdapterWindows(std::string device_id);
    virtual ~AdapterWindows();

    virtual void* underlying() const override;

    virtual std::string identifier() override;
    virtual BluetoothAddress address() override;

    virtual void power_on() override;
    virtual void power_off() override;
    virtual bool is_powered() override;

    virtual void scan_start() override;
    virtual void scan_stop() override;
    virtual void scan_for(int timeout_ms) override;
    virtual bool scan_is_active() override;
    virtual std::vector<std::shared_ptr<PeripheralBase>> scan_get_results() override;

    virtual std::vector<std::shared_ptr<PeripheralBase>> get_paired_peripherals() override;
    virtual std::vector<std::shared_ptr<PeripheralBase>> get_connected_peripherals() override;

    virtual bool bluetooth_enabled() override;

  private:
    static std::shared_ptr<PeripheralWindows> _make_peripheral(advertising_data_t data);
    friend struct PeripheralWindowsChecks;

    struct ScanCallbackResult {
        Peripheral peripheral;
        std::function<void(Peripheral)> callback;
    };

    BluetoothAdapter adapter_;
    std::string identifier_;

    struct Advertisement::BluetoothLEAdvertisementWatcher scanner_;
    winrt::event_token scanner_received_token_;
    winrt::event_token scanner_stopped_token_;

    Radio radio_;
    winrt::event_token radio_state_changed_token_;

    std::atomic_bool scan_is_active_{false};
    std::condition_variable scan_stop_cv_;
    std::mutex scan_stop_mutex_;
    // Keeps WinRT callbacks from using this object while it is being destroyed.
    std::mutex callback_lifetime_mutex_;
    std::mutex scan_update_mutex_;
    std::map<BluetoothAddress, std::shared_ptr<PeripheralWindows>> peripherals_;
    std::map<BluetoothAddress, std::shared_ptr<PeripheralBase>> seen_peripherals_;

    void on_power_state_changed(Radio const& sender, Foundation::IInspectable const&);

    void _on_scanner_stopped(
        const Advertisement::BluetoothLEAdvertisementWatcher& watcher,
        const Advertisement::BluetoothLEAdvertisementWatcherStoppedEventArgs args);

    void _on_scanner_received(
        const Advertisement::BluetoothLEAdvertisementWatcher& watcher,
        const Advertisement::BluetoothLEAdvertisementReceivedEventArgs args);
    bool _on_scanner_received_guarded(
        const Advertisement::BluetoothLEAdvertisementWatcher& watcher,
        const Advertisement::BluetoothLEAdvertisementReceivedEventArgs& args,
        unsigned long* out_exception_code,
        void** out_exception_address,
        unsigned long* processing_stage,
        ScanCallbackResult* callback_result);
    void _on_scanner_received_impl(
        const Advertisement::BluetoothLEAdvertisementWatcher& watcher,
        const Advertisement::BluetoothLEAdvertisementReceivedEventArgs& args,
        unsigned long* processing_stage,
        ScanCallbackResult* callback_result);

    std::vector<std::shared_ptr<PeripheralBase>> _get_peripherals_from_selector(const winrt::hstring& aqs_filter);

    void _scan_stopped_callback();
    void _scan_received_callback(advertising_data_t data, ScanCallbackResult* callback_result);
};

}  // namespace OrbBle

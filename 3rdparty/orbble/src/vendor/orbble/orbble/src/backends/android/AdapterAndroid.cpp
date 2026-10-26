#include "AdapterAndroid.h"
#include "BackendAndroid.h"
#include "BuilderBase.h"
#include "CommonUtils.h"
#include "PeripheralAndroid.h"
#include "orbble/Peripheral.h"

#include <types/android/bluetooth/BluetoothDevice.h>
#include <types/android/bluetooth/le/ScanResult.h>
#include <android/log.h>
#include <fmt/core.h>
#include <jni.h>
#include <stdexcept>
#include <thread>

using namespace OrbBle;

namespace {

void StartFilteredScan(OrbBle::Android::BluetoothScanner& scanner,
                       OrbBle::Android::Bridge::ScanCallback& callback,
                       const char* service_uuid) {
    JNIEnv* env = OrbJNI::VM::env();
    if (env == nullptr) {
        throw std::runtime_error("JNIEnv is unavailable for Android BLE scan.");
    }

    const jobject scanner_obj = scanner.get();
    const jobject callback_obj = callback.get();
    if (scanner_obj == nullptr || callback_obj == nullptr) {
        throw std::runtime_error("Android BLE scan bridge objects are unavailable.");
    }

    const jclass callback_class = env->GetObjectClass(callback_obj);
    if (callback_class == nullptr) {
        throw std::runtime_error("Failed to resolve Android BLE scan callback class.");
    }

    const jmethodID start_scan_method = env->GetStaticMethodID(
        callback_class, "startScan",
        "(Landroid/bluetooth/le/BluetoothLeScanner;Ljava/lang/String;Lcom/orb/orbble/bridge/ScanCallback;)V");
    OrbJNI::Object<OrbJNI::LocalRef, jobject>::check_exception(env);
    if (start_scan_method == nullptr) {
        env->DeleteLocalRef(callback_class);
        throw std::runtime_error("Failed to resolve Android BLE scan entrypoint.");
    }

    const jstring service_uuid_ref = env->NewStringUTF(service_uuid != nullptr ? service_uuid : "");
    if (service_uuid_ref == nullptr) {
        env->DeleteLocalRef(callback_class);
        throw std::runtime_error("Failed to allocate Android BLE scan UUID string.");
    }

    try {
        env->CallStaticVoidMethod(callback_class, start_scan_method, scanner_obj, service_uuid_ref, callback_obj);
        OrbJNI::Object<OrbJNI::LocalRef, jobject>::check_exception(env);
    } catch (...) {
        env->DeleteLocalRef(service_uuid_ref);
        env->DeleteLocalRef(callback_class);
        throw;
    }

    env->DeleteLocalRef(service_uuid_ref);
    env->DeleteLocalRef(callback_class);
}

}  // namespace

bool AdapterAndroid::bluetooth_enabled() { return BackendAndroid::get()->bluetooth_enabled(); }

AdapterAndroid::AdapterAndroid() {
    _btScanCallback.set_callback_onScanResult([this](Android::ScanResult scan_result) {
        std::string address = scan_result.getDevice().getAddress();

        std::shared_ptr<PeripheralAndroid> base_peripheral;
        bool first_seen_in_current_scan = false;
        {
            std::lock_guard<std::mutex> lock(this->scan_results_mutex_);
            auto existing = this->peripherals_.find(address);
            if (existing == this->peripherals_.end()) {
                // If the incoming peripheral has never been seen before, create and save a reference to it.
                base_peripheral = std::make_shared<PeripheralAndroid>(scan_result.getDevice());
                this->peripherals_.insert(std::make_pair(address, base_peripheral));
            } else {
                base_peripheral = existing->second;
            }

            base_peripheral->update_advertising_data(scan_result);

            // Check if the device has been seen before, to forward the correct call to the user.
            first_seen_in_current_scan = this->seen_peripherals_.count(address) == 0;
            if (first_seen_in_current_scan) {
                // Store it in our table of seen peripherals
                this->seen_peripherals_.insert(std::make_pair(address, base_peripheral));
            }
        }

        // Convert the base object into an external-facing Peripheral object
        Peripheral peripheral = Factory::build(base_peripheral);

        if (first_seen_in_current_scan) {
            SAFE_CALLBACK_CALL(this->_callback_on_scan_found, peripheral);
        } else {
            SAFE_CALLBACK_CALL(this->_callback_on_scan_updated, peripheral);
        }
    });

    _btScanCallback.set_callback_onScanFailed([this](int error_code) {
        this->scan_error_code_.store(error_code);
    });
}

AdapterAndroid::~AdapterAndroid() {}

void* AdapterAndroid::underlying() const { return nullptr; }

std::string AdapterAndroid::identifier() { return _btAdapter.getName(); }

BluetoothAddress AdapterAndroid::address() { return BluetoothAddress(_btAdapter.getAddress()); }

void AdapterAndroid::power_on() {
    // NOTE: This feature was deprecated in API level 33.
    // Despite us targeting API level 31, we'll play nicely and not call this method.
    // https://developer.android.com/reference/android/bluetooth/BluetoothAdapter#enable()
}

void AdapterAndroid::power_off() {
    // NOTE: This feature was deprecated in API level 33.
    // Despite us targeting API level 31, we'll play nicely and not call this method.
    // https://developer.android.com/reference/android/bluetooth/BluetoothAdapter#disable()
}

bool AdapterAndroid::is_powered() { return _btAdapter.isEnabled(); }

void AdapterAndroid::scan_start() {
    {
        std::lock_guard<std::mutex> lock(scan_results_mutex_);
        seen_peripherals_.clear();
    }
    scan_error_code_.store(0);

    // Android returns null from getBluetoothLeScanner() while Bluetooth is off.
    // The backend is a singleton, so the scanner captured during construction can
    // otherwise remain null after the user enables Bluetooth without restarting
    // the application. Refresh it for every scan attempt.
    if (!_btAdapter.isEnabled()) {
        throw std::runtime_error("Android Bluetooth is disabled or unavailable.");
    }
    _btScanner = _btAdapter.getBluetoothLeScanner();
    if (_btScanner.get() == nullptr) {
        throw std::runtime_error(
            "Android Bluetooth LE scanner is unavailable. Ensure Bluetooth is enabled and the device supports Bluetooth LE.");
    }

    StartFilteredScan(_btScanner, _btScanCallback, nullptr);
    scanning_ = true;
    SAFE_CALLBACK_CALL(this->_callback_on_scan_start);
}

void AdapterAndroid::scan_stop() {
    if (_btScanner.get() != nullptr) {
        _btScanner.stopScan(_btScanCallback);
    }
    scanning_ = false;
    SAFE_CALLBACK_CALL(this->_callback_on_scan_stop);
}

void AdapterAndroid::scan_for(int timeout_ms) {
    scan_start();
    std::this_thread::sleep_for(std::chrono::milliseconds(timeout_ms));
    scan_stop();

    const int scan_error_code = scan_error_code_.load();
    if (scan_error_code != 0) {
        throw std::runtime_error("Android BLE scan failed with error code " + std::to_string(scan_error_code) + ".");
    }
}

bool AdapterAndroid::scan_is_active() { return scanning_; }

SharedPtrVector<PeripheralBase> AdapterAndroid::scan_get_results() {
    std::lock_guard<std::mutex> lock(scan_results_mutex_);
    return Util::values(seen_peripherals_);
}

SharedPtrVector<PeripheralBase> AdapterAndroid::get_paired_peripherals() {
    SharedPtrVector<PeripheralBase> peripherals;

    auto paired_list = _btAdapter.getBondedDevices();
    for (auto& device : paired_list) {
        peripherals.push_back(std::make_shared<PeripheralAndroid>(device));
    }

    return peripherals;
}

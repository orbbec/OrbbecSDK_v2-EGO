#pragma once

#include "orbjni/Common.hpp"
#include "orbjni/Registry.hpp"
#include "types/android/bluetooth/BluetoothDevice.h"
#include "types/android/bluetooth/le/BluetoothScanner.h"

namespace OrbBle {
namespace Android {

class BluetoothAdapter {
  public:
    BluetoothAdapter(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj);
    virtual ~BluetoothAdapter() = default;

    std::string getName();
    std::string getAddress();
    bool isEnabled();
    int getState();

    BluetoothScanner getBluetoothLeScanner();
    std::vector<BluetoothDevice> getBondedDevices();

    // NOTE: The correct way to request a BluetoothAdapter is to go though the BluetoothManager,
    // as described in https://developer.android.com/reference/android/bluetooth/BluetoothManager#getAdapter()
    // However, for simplicity, we are using a direct call to BluetoothAdapter.getDefaultAdapter() which is
    // deprecated in API 31 but still works. We'll need to implement a backend bypass to get a Context
    // object and call getSystemService(Context.BLUETOOTH_SERVICE) to get the BluetoothManager.

    // NOTE: Android BluetoothAdapter and BluetoothScanner classes are singletons, but so is this
    // class, so we don't need to make them static.
    static BluetoothAdapter getDefaultAdapter();
    jobject get() const { return _obj.get(); }  // TODO: Remove once nothing uses this

  private:
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> _obj;

    // Static JNI resources managed by Registrar
    static OrbJNI::GlobalRef<jclass> _cls;
    static jmethodID _method_getName;
    static jmethodID _method_getAddress;
    static jmethodID _method_isEnabled;
    static jmethodID _method_getState;
    static jmethodID _method_getBluetoothLeScanner;
    static jmethodID _method_getBondedDevices;
    static jmethodID _method_getDefaultAdapter;

    // JNI descriptors for auto-registration
    static const OrbJNI::JNIDescriptor instance_descriptor;
    static const OrbJNI::StaticJNIDescriptor static_descriptor;
    static const OrbJNI::AutoRegister<BluetoothAdapter> registrar;
};

}  // namespace Android
}  // namespace OrbBle
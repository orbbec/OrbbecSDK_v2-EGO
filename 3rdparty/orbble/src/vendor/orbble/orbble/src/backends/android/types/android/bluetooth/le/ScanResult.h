#pragma once

#include "orbjni/Common.hpp"
#include "orbjni/Registry.hpp"

#include "types/android/bluetooth/BluetoothDevice.h"
#include "types/android/bluetooth/le/ScanRecord.h"

namespace OrbBle {
namespace Android {

class ScanResult {
  public:
    ScanResult(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj);

    BluetoothDevice getDevice();
    int16_t getRssi();
    int16_t getTxPower();
    bool isConnectable();
    ScanRecord getScanRecord();
    std::string toString();

  private:
    // Underlying JNI object
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> _obj;

    // Static JNI resources managed by Registrar
    static OrbJNI::GlobalRef<jclass> _cls;
    static jmethodID _method_getDevice;
    static jmethodID _method_getRssi;
    static jmethodID _method_getTxPower;
    static jmethodID _method_isConnectable;
    static jmethodID _method_getScanRecord;
    static jmethodID _method_toString;

    // JNI descriptor for auto-registration
    static const OrbJNI::JNIDescriptor descriptor;
    static const OrbJNI::AutoRegister<ScanResult> registrar;
};

}  // namespace Android
}  // namespace OrbBle

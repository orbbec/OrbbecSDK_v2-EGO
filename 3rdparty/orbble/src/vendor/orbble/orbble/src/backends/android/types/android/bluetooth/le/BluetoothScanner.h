#pragma once

#include "orbjni/Common.hpp"
#include "bridge/ScanCallback.h"

namespace OrbBle {
namespace Android {

class BluetoothScanner {
  public:
    BluetoothScanner(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj);

    void startScan(Bridge::ScanCallback& callback);
    void stopScan(Bridge::ScanCallback& callback);

    std::string toString();

    jobject get() const { return _obj.get(); }  // TODO: Remove once nothing uses this

  private:
    // Underlying JNI object - Use OrbJNI::Object with GlobalRef
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> _obj;

    // Static JNI resources managed by Registrar
    static OrbJNI::GlobalRef<jclass> _cls;
    static jmethodID _constructor;
    static jmethodID _method_startScan;
    static jmethodID _method_stopScan;
    static jmethodID _method_toString;

    // JNI descriptor for auto-registration
    static const OrbJNI::JNIDescriptor descriptor;
    static const OrbJNI::AutoRegister<BluetoothScanner> registrar;
};

}  // namespace Android
}  // namespace OrbBle

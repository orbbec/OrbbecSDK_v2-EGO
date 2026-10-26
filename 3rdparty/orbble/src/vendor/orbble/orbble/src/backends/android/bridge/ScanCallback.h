#pragma once

#include <kvn_safe_callback.hpp>
#include <map>
#include "types/android/bluetooth/le/ScanResult.h"
#include "orbjni/Common.hpp"
#include "orbjni/Registry.hpp"

namespace OrbBle {
namespace Android {
namespace Bridge {

class ScanCallback {
  public:
    ScanCallback();
    virtual ~ScanCallback();
    jobject get() const { return _obj.get(); }  // TODO: Remove once nothing uses this

    void set_callback_onScanResult(std::function<void(Android::ScanResult)> callback);
    void set_callback_onBatchScanResults(std::function<void()> callback);
    void set_callback_onScanFailed(std::function<void(int)> callback);

    // Not for public use
    static void jni_onScanResultCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz, jint callback_type,
                                         Android::ScanResult scan_result);
    static void jni_onBatchScanResultsCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz,
                                              OrbJNI::Object<OrbJNI::GlobalRef, jobject> results);
    static void jni_onScanFailedCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz, jint error_code);

  private:
    // Underlying JNI object - Use OrbJNI::Object with GlobalRef
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> _obj;

    // Map for instance tracking - Key should be comparable using JniObjectComparator
    static kvn::safe_map<OrbJNI::Object<OrbJNI::GlobalRef, jobject>, ScanCallback*,
                         OrbJNI::ObjectComparator<OrbJNI::GlobalRef, jobject>>
        _map;

    // Callbacks
    kvn::safe_callback<void(Android::ScanResult)> _callback_onScanResult;
    kvn::safe_callback<void()> _callback_onBatchScanResults;
    kvn::safe_callback<void(int)> _callback_onScanFailed;

    // Static JNI resources managed by Registrar
    static OrbJNI::GlobalRef<jclass> _cls;
    static jmethodID _constructor;

    // JNI descriptor for auto-registration
    static const OrbJNI::JNIDescriptor descriptor;
    static const OrbJNI::AutoRegister<ScanCallback> registrar;
};

}  // namespace Bridge
}  // namespace Android
}  // namespace OrbBle

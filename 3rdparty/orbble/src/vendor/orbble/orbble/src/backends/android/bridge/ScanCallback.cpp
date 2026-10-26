#include "ScanCallback.h"
#include <CommonUtils.h>
#include <android/log.h>
#include <fmt/format.h>

namespace OrbBle {
namespace Android {
namespace Bridge {

// Define static JNI resources
OrbJNI::GlobalRef<jclass> ScanCallback::_cls;
jmethodID ScanCallback::_constructor = nullptr;

// Define the JNI descriptor
const OrbJNI::JNIDescriptor ScanCallback::descriptor{
    "com/orb/orbble/bridge/ScanCallback", // Java class name
    &_cls,                                       // Where to store the jclass
    {                                            // Methods to preload
     {"<init>", "()V", &_constructor}            // Constructor
    }};

const OrbJNI::AutoRegister<ScanCallback> ScanCallback::registrar{&descriptor};

kvn::safe_map<OrbJNI::Object<OrbJNI::GlobalRef, jobject>, ScanCallback*,
                     OrbJNI::ObjectComparator<OrbJNI::GlobalRef, jobject>>
    ScanCallback::_map;

ScanCallback::ScanCallback() : _obj() {
    if (!_cls.get()) {
        throw std::runtime_error("ScanCallback JNI resources not preloaded. Ensure OrbJNI::Registrar::preload() is called.");
    }

    OrbJNI::Env env;
    jobject local_obj = env->NewObject(_cls.get(), _constructor);
    if (local_obj == nullptr) {
        throw std::runtime_error("Failed to create ScanCallback Java instance");
    }

    _obj = OrbJNI::Object<OrbJNI::GlobalRef, jobject>(local_obj);
    env->DeleteLocalRef(local_obj);

    ScanCallback::_map.insert(_obj, this);
}

ScanCallback::~ScanCallback() { ScanCallback::_map.erase(_obj); }

void ScanCallback::set_callback_onScanResult(std::function<void(Android::ScanResult)> callback) {
    if (callback) {
        _callback_onScanResult.load(callback);
    } else {
        _callback_onScanResult.unload();
    }
}

void ScanCallback::set_callback_onBatchScanResults(std::function<void()> callback) {
    if (callback) {
        _callback_onBatchScanResults.load(callback);
    } else {
        _callback_onBatchScanResults.unload();
    }
}

void ScanCallback::set_callback_onScanFailed(std::function<void(int)> callback) {
    if (callback) {
        _callback_onScanFailed.load(callback);
    } else {
        _callback_onScanFailed.unload();
    }
}

void ScanCallback::jni_onScanResultCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz, jint callback_type,
                                            OrbBle::Android::ScanResult scan_result) {
    auto callback_opt = ScanCallback::_map.get(thiz);
    if (!callback_opt) {
        ORBBLE_LOG_FATAL("Failed to find ScanCallback object. This should never happen.");
        // TODO: Throw an exception
        return;
    }

    ScanCallback* obj = callback_opt.value();

    auto msg = fmt::format("onScanResultCallback: {}", scan_result.toString());
    __android_log_write(ANDROID_LOG_DEBUG, "OrbBle", msg.c_str());

    SAFE_CALLBACK_CALL(obj->_callback_onScanResult, scan_result);
}

void ScanCallback::jni_onBatchScanResultsCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz,
                                                 OrbJNI::Object<OrbJNI::GlobalRef, jobject> results) {
    auto callback_opt = ScanCallback::_map.get(thiz);
    if (!callback_opt) {
        ORBBLE_LOG_FATAL("Failed to find ScanCallback object. This should never happen.");
        // TODO: Throw an exception
        return;
    }

    __android_log_write(ANDROID_LOG_DEBUG, "OrbBle", "onBatchScanResultsCallback");
    // TODO: Implement
}

void ScanCallback::jni_onScanFailedCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz, jint error_code) {
    auto callback_opt = ScanCallback::_map.get(thiz);
    if (!callback_opt) {
        ORBBLE_LOG_FATAL("Failed to find ScanCallback object. This should never happen.");
        // TODO: Throw an exception
        return;
    }

    ScanCallback* callback = callback_opt.value();
    auto msg = fmt::format("onScanFailedCallback: error_code={}", error_code);
    __android_log_write(ANDROID_LOG_WARN, "OrbBle", msg.c_str());
    SAFE_CALLBACK_CALL(callback->_callback_onScanFailed, error_code);
}
}  // namespace Bridge
}  // namespace Android
}  // namespace OrbBle

extern "C" {
// clang-format off
JNIEXPORT void JNICALL Java_com_orb_orbble_bridge_ScanCallback_onScanResultCallback(JNIEnv *env, jobject thiz, jint callback_type, jobject result) {
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj(thiz);
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> result_obj(result);
    OrbBle::Android::ScanResult scan_result(result_obj);
    OrbJNI::Runner::get().enqueue([thiz_obj, callback_type, scan_result]() {
        OrbBle::Android::Bridge::ScanCallback::jni_onScanResultCallback(thiz_obj, callback_type, scan_result);
    });
}

JNIEXPORT void JNICALL Java_com_orb_orbble_bridge_ScanCallback_onScanFailedCallback(JNIEnv *env, jobject thiz, jint error_code) {
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj(thiz);
    OrbJNI::Runner::get().enqueue([thiz_obj, error_code]() {
        OrbBle::Android::Bridge::ScanCallback::jni_onScanFailedCallback(thiz_obj, error_code);
    });
}

JNIEXPORT void JNICALL Java_com_orb_orbble_bridge_ScanCallback_onBatchScanResultsCallback(JNIEnv *env, jobject thiz, jobject results) {
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj(thiz);
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> results_obj(results);
    OrbJNI::Runner::get().enqueue([thiz_obj, results_obj]() {
        OrbBle::Android::Bridge::ScanCallback::jni_onBatchScanResultsCallback(thiz_obj, results_obj);
    });
}
// clang-format on
}

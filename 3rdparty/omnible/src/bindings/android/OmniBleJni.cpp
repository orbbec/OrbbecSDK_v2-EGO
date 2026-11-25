#include <jni.h>

#include <android/log.h>

#include "libobsensor/h/OmniBle.h"
#include "platform/android/AndroidBackend.h"
#if defined(OMNIBLE_HAS_ANDROID_BRIDGE)
#include "OmniBleAndroidBridge.h"
#endif

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

namespace {

struct JniRealtimeScanContext {
    JavaVM* vm = nullptr;
    jobject callback = nullptr;
    jclass device_class = nullptr;
    jmethodID callback_method = nullptr;
    jmethodID device_ctor = nullptr;
};

OmniBleHandle ToHandle(jlong native_handle) {
    return reinterpret_cast<OmniBleHandle>(native_handle);
}

// JNI entry points that return an object cannot also return a status code, so
// the last native status is kept per thread. Kotlin reads it immediately after
// a null result, on the same thread that made the call, which preserves the
// distinction between timeout, disconnected and remote error instead of
// collapsing every failure into OMNIBLE_STATUS_OPERATION_FAILED.
thread_local jint g_last_operation_status = static_cast<jint>(OMNIBLE_STATUS_OK);

void RecordStatus(OmniBleStatus status) {
    g_last_operation_status = static_cast<jint>(status);
}

std::string JStringToStdString(JNIEnv* env, jstring text) {
    if (env == nullptr || text == nullptr) {
        return {};
    }

    const char* chars = env->GetStringUTFChars(text, nullptr);
    if (chars == nullptr) {
        return {};
    }

    const std::string result(chars);
    env->ReleaseStringUTFChars(text, chars);
    return result;
}

std::vector<uint8_t> JByteArrayToVector(JNIEnv* env, jbyteArray data) {
    if (env == nullptr || data == nullptr) {
        return {};
    }

    const jsize length = env->GetArrayLength(data);
    std::vector<uint8_t> result(static_cast<size_t>(length));
    if (length > 0) {
        env->GetByteArrayRegion(data, 0, length, reinterpret_cast<jbyte*>(result.data()));
    }
    return result;
}

std::vector<std::string> JObjectArrayToStringVector(JNIEnv* env, jobjectArray items) {
    if (env == nullptr || items == nullptr) {
        return {};
    }

    const jsize count = env->GetArrayLength(items);
    std::vector<std::string> result;
    result.reserve(static_cast<size_t>(count));
    for (jsize index = 0; index < count; ++index) {
        jstring item = static_cast<jstring>(env->GetObjectArrayElement(items, index));
        result.push_back(JStringToStdString(env, item));
        if (item != nullptr) {
            env->DeleteLocalRef(item);
        }
    }
    return result;
}

JNIEnv* GetJniEnv(JavaVM* vm, bool* out_detach_required) {
    if (out_detach_required != nullptr) {
        *out_detach_required = false;
    }
    if (vm == nullptr) {
        return nullptr;
    }

    JNIEnv* env = nullptr;
    const jint get_env_result = vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    if (get_env_result == JNI_OK) {
        return env;
    }
    if (get_env_result != JNI_EDETACHED) {
        return nullptr;
    }

    if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK) {
        return nullptr;
    }

    if (out_detach_required != nullptr) {
        *out_detach_required = true;
    }
    return env;
}

jobject CreateJavaScanDevice(JNIEnv* env, const OmniBleDeviceInfo& device, jclass device_class, jmethodID ctor) {
    if (env == nullptr || device_class == nullptr || ctor == nullptr) {
        return nullptr;
    }

    jstring name = env->NewStringUTF(device.device_name);
    if (name == nullptr) {
        return nullptr;
    }

    jstring address = env->NewStringUTF(device.device_address);
    if (address == nullptr) {
        env->DeleteLocalRef(name);
        return nullptr;
    }

    jobject item = env->NewObject(
        device_class, ctor, name, address, static_cast<jint>(device.rssi),
        device.is_connectable != 0 ? JNI_TRUE : JNI_FALSE);
    env->DeleteLocalRef(name);
    env->DeleteLocalRef(address);
    return item;
}

void ReleaseRealtimeScanContext(JNIEnv* env, JniRealtimeScanContext* context) {
    if (env == nullptr || context == nullptr) {
        return;
    }

    if (context->callback != nullptr) {
        env->DeleteGlobalRef(context->callback);
        context->callback = nullptr;
    }
    if (context->device_class != nullptr) {
        env->DeleteGlobalRef(context->device_class);
        context->device_class = nullptr;
    }
}

void RealtimeScanResultCallback(const OmniBleDeviceInfo* device, OmniBleScanEventType event_type, void* user_data) {
    if (device == nullptr || user_data == nullptr) {
        return;
    }

    auto* context = static_cast<JniRealtimeScanContext*>(user_data);
    if (context->vm == nullptr || context->callback == nullptr || context->device_class == nullptr ||
        context->callback_method == nullptr || context->device_ctor == nullptr) {
        return;
    }

    bool detach_required = false;
    JNIEnv* env = GetJniEnv(context->vm, &detach_required);
    if (env == nullptr) {
        return;
    }

    jobject java_device = CreateJavaScanDevice(env, *device, context->device_class, context->device_ctor);
    if (java_device != nullptr) {
        env->CallVoidMethod(context->callback, context->callback_method, java_device, static_cast<jint>(event_type));
        env->DeleteLocalRef(java_device);
    }

    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }

    if (detach_required) {
        context->vm->DetachCurrentThread();
    }
}

std::vector<OmniBleDeviceInfo> ScanDevices(OmniBleHandle handle, int timeout_ms, OmniBleStatus* out_status) {
    if (out_status == nullptr) {
        return {};
    }

    size_t count = 0;
    *out_status = OmniBle_ScanDevices(handle, timeout_ms, nullptr, &count);
    if (*out_status != OMNIBLE_STATUS_OK) {
        return {};
    }

    std::vector<OmniBleDeviceInfo> devices(count);
    while (true) {
        size_t capacity = devices.size();
        *out_status = OmniBle_ScanDevices(handle, timeout_ms, devices.data(), &capacity);
        if (*out_status == OMNIBLE_STATUS_OK) {
            devices.resize(capacity);
            return devices;
        }

        if (*out_status != OMNIBLE_STATUS_BUFFER_TOO_SMALL) {
            return {};
        }

        devices.resize(capacity);
    }
}

jobjectArray ScanDevicesToJava(JNIEnv* env, const OmniBleDeviceInfo* devices, size_t device_count) {
    jclass device_class = env->FindClass("com/omnible/OmniBleScanDevice");
    if (device_class == nullptr) {
        return nullptr;
    }

    jmethodID ctor = env->GetMethodID(device_class, "<init>", "(Ljava/lang/String;Ljava/lang/String;IZ)V");
    if (ctor == nullptr) {
        env->DeleteLocalRef(device_class);
        return nullptr;
    }

    jobjectArray result = env->NewObjectArray(static_cast<jsize>(device_count), device_class, nullptr);
    if (result == nullptr) {
        env->DeleteLocalRef(device_class);
        return nullptr;
    }

    for (size_t index = 0; index < device_count; ++index) {
        jobject item = CreateJavaScanDevice(env, devices[index], device_class, ctor);
        if (item == nullptr) {
            env->DeleteLocalRef(device_class);
            return nullptr;
        }

        env->SetObjectArrayElement(result, static_cast<jsize>(index), item);
        env->DeleteLocalRef(item);
    }

    env->DeleteLocalRef(device_class);
    return result;
}

jobjectArray ScanDevicesToJava(JNIEnv* env, const std::vector<OmniBleDeviceInfo>& devices) {
    return ScanDevicesToJava(env, devices.data(), devices.size());
}

jobject CreateWifiConfigResponse(JNIEnv* env, const OmniBleWifiConfigResponse& response) {
    jclass response_class = env->FindClass("com/omnible/OmniBleWifiConfigResponse");
    if (response_class == nullptr) {
        return nullptr;
    }

    jmethodID ctor = env->GetMethodID(response_class, "<init>", "(ILjava/lang/String;)V");
    if (ctor == nullptr) {
        env->DeleteLocalRef(response_class);
        return nullptr;
    }

    jstring reason = env->NewStringUTF(response.reason);
    if (reason == nullptr) {
        env->DeleteLocalRef(response_class);
        return nullptr;
    }

    jobject result = env->NewObject(response_class, ctor, static_cast<jint>(response.result), reason);
    env->DeleteLocalRef(reason);
    env->DeleteLocalRef(response_class);
    return result;
}

jobject CreateIpResponse(JNIEnv* env, const OmniBleIpResponse& response) {
    jclass response_class = env->FindClass("com/omnible/OmniBleIpResponse");
    if (response_class == nullptr) {
        return nullptr;
    }

    jmethodID ctor = env->GetMethodID(response_class, "<init>", "(ILjava/lang/String;Ljava/lang/String;)V");
    if (ctor == nullptr) {
        env->DeleteLocalRef(response_class);
        return nullptr;
    }

    jstring ip = env->NewStringUTF(response.ip);
    if (ip == nullptr) {
        env->DeleteLocalRef(response_class);
        return nullptr;
    }

    jstring reason = env->NewStringUTF(response.reason);
    if (reason == nullptr) {
        env->DeleteLocalRef(ip);
        env->DeleteLocalRef(response_class);
        return nullptr;
    }

    jobject result = env->NewObject(response_class, ctor, static_cast<jint>(response.result), ip, reason);
    env->DeleteLocalRef(ip);
    env->DeleteLocalRef(reason);
    env->DeleteLocalRef(response_class);
    return result;
}

jobject CreateWifiScanResponse(JNIEnv* env, OmniBleStatus status, const OmniBleWifiScanResult* results,
                               size_t result_count, uint8_t device_status_code,
                               const char* error_message = "") {
    if (env == nullptr) {
        return nullptr;
    }

    jclass response_class = env->FindClass("com/omnible/OmniBleWifiScanResponse");
    if (response_class == nullptr) {
        return nullptr;
    }

    jmethodID response_ctor = env->GetMethodID(
        response_class, "<init>", "(ILjava/util/List;ILjava/lang/String;)V");
    if (response_ctor == nullptr) {
        env->DeleteLocalRef(response_class);
        return nullptr;
    }

    jclass list_class = env->FindClass("java/util/ArrayList");
    if (list_class == nullptr) {
        env->DeleteLocalRef(response_class);
        return nullptr;
    }

    jmethodID list_ctor = env->GetMethodID(list_class, "<init>", "(I)V");
    jmethodID list_add = env->GetMethodID(list_class, "add", "(Ljava/lang/Object;)Z");
    if (list_ctor == nullptr || list_add == nullptr) {
        env->DeleteLocalRef(list_class);
        env->DeleteLocalRef(response_class);
        return nullptr;
    }

    jobject java_results = env->NewObject(list_class, list_ctor, static_cast<jint>(result_count));
    if (java_results == nullptr) {
        env->DeleteLocalRef(list_class);
        env->DeleteLocalRef(response_class);
        return nullptr;
    }

    jclass result_class = env->FindClass("com/omnible/OmniBleWifiScanResult");
    if (result_class == nullptr) {
        env->DeleteLocalRef(java_results);
        env->DeleteLocalRef(list_class);
        env->DeleteLocalRef(response_class);
        return nullptr;
    }

    jmethodID result_ctor = env->GetMethodID(result_class, "<init>", "(Ljava/lang/String;)V");
    if (result_ctor == nullptr) {
        env->DeleteLocalRef(result_class);
        env->DeleteLocalRef(java_results);
        env->DeleteLocalRef(list_class);
        env->DeleteLocalRef(response_class);
        return nullptr;
    }

    for (size_t index = 0; index < result_count; ++index) {
        jstring ssid = env->NewStringUTF(results[index].ssid);
        if (ssid == nullptr) {
            env->DeleteLocalRef(result_class);
            env->DeleteLocalRef(java_results);
            env->DeleteLocalRef(list_class);
            env->DeleteLocalRef(response_class);
            return nullptr;
        }

        jobject item = env->NewObject(result_class, result_ctor, ssid);
        env->DeleteLocalRef(ssid);
        if (item == nullptr) {
            env->DeleteLocalRef(result_class);
            env->DeleteLocalRef(java_results);
            env->DeleteLocalRef(list_class);
            env->DeleteLocalRef(response_class);
            return nullptr;
        }

        env->CallBooleanMethod(java_results, list_add, item);
        env->DeleteLocalRef(item);
        if (env->ExceptionCheck()) {
            env->DeleteLocalRef(result_class);
            env->DeleteLocalRef(java_results);
            env->DeleteLocalRef(list_class);
            env->DeleteLocalRef(response_class);
            return nullptr;
        }
    }

    jstring java_error_message = env->NewStringUTF(error_message);
    if (java_error_message == nullptr) {
        env->DeleteLocalRef(result_class);
        env->DeleteLocalRef(java_results);
        env->DeleteLocalRef(list_class);
        env->DeleteLocalRef(response_class);
        return nullptr;
    }

    jobject response = env->NewObject(
        response_class, response_ctor, static_cast<jint>(status), java_results,
        static_cast<jint>(device_status_code), java_error_message);
    env->DeleteLocalRef(java_error_message);
    env->DeleteLocalRef(result_class);
    env->DeleteLocalRef(java_results);
    env->DeleteLocalRef(list_class);
    env->DeleteLocalRef(response_class);
    return response;
}

jobject CreateJavaBatchProvisionResult(JNIEnv* env, const OmniBleBatchProvisionResult& result, jclass result_class,
                                       jmethodID result_ctor);

struct BatchProvisionCollector {
    JavaVM* vm = nullptr;
    jobject progress_callback = nullptr;
    jclass result_class = nullptr;
    jmethodID progress_callback_method = nullptr;
    jmethodID result_ctor = nullptr;
};

void ReleaseBatchProvisionProgressContext(JNIEnv* env, BatchProvisionCollector* collector) {
    if (env == nullptr || collector == nullptr) {
        return;
    }
    if (collector->progress_callback != nullptr) {
        env->DeleteGlobalRef(collector->progress_callback);
        collector->progress_callback = nullptr;
    }
    if (collector->result_class != nullptr) {
        env->DeleteGlobalRef(collector->result_class);
        collector->result_class = nullptr;
    }
    collector->progress_callback_method = nullptr;
    collector->result_ctor = nullptr;
    collector->vm = nullptr;
}

bool InitializeBatchProvisionProgressContext(JNIEnv* env, jobject progress_callback,
                                             BatchProvisionCollector* collector) {
    if (collector == nullptr || progress_callback == nullptr) {
        return true;
    }
    if (env == nullptr || env->GetJavaVM(&collector->vm) != JNI_OK || collector->vm == nullptr) {
        return false;
    }

    collector->progress_callback = env->NewGlobalRef(progress_callback);
    jclass local_result_class = env->FindClass("com/omnible/OmniBleBatchProvisionResult");
    if (collector->progress_callback == nullptr || local_result_class == nullptr) {
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        ReleaseBatchProvisionProgressContext(env, collector);
        return false;
    }

    collector->result_class = static_cast<jclass>(env->NewGlobalRef(local_result_class));
    env->DeleteLocalRef(local_result_class);
    if (collector->result_class == nullptr) {
        ReleaseBatchProvisionProgressContext(env, collector);
        return false;
    }

    collector->result_ctor = env->GetMethodID(
        collector->result_class, "<init>",
        "(ILjava/lang/String;Ljava/lang/String;IIILjava/lang/String;JJJJJILjava/lang/String;)V");
    jclass local_callback_class = env->GetObjectClass(progress_callback);
    if (local_callback_class != nullptr) {
        collector->progress_callback_method = env->GetMethodID(
            local_callback_class, "onProgress", "(Lcom/omnible/OmniBleBatchProvisionResult;)V");
        env->DeleteLocalRef(local_callback_class);
    }
    if (collector->result_ctor == nullptr || collector->progress_callback_method == nullptr || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        ReleaseBatchProvisionProgressContext(env, collector);
        return false;
    }
    return true;
}

void DispatchBatchProvisionProgress(const OmniBleBatchProvisionResult& result, BatchProvisionCollector* collector) {
    if (collector == nullptr || collector->vm == nullptr || collector->progress_callback == nullptr ||
        collector->result_class == nullptr || collector->progress_callback_method == nullptr ||
        collector->result_ctor == nullptr) {
        return;
    }

    bool detach_required = false;
    JNIEnv* env = GetJniEnv(collector->vm, &detach_required);
    if (env == nullptr) {
        return;
    }

    jobject java_result = CreateJavaBatchProvisionResult(env, result, collector->result_class, collector->result_ctor);
    if (java_result != nullptr) {
        env->CallVoidMethod(collector->progress_callback, collector->progress_callback_method, java_result);
        env->DeleteLocalRef(java_result);
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    if (detach_required) {
        collector->vm->DetachCurrentThread();
    }
}

void CollectBatchProvisionResult(const OmniBleBatchProvisionResult* result, void* user_data) {
    if (result == nullptr || user_data == nullptr) {
        return;
    }

    DispatchBatchProvisionProgress(*result, static_cast<BatchProvisionCollector*>(user_data));
}

std::vector<OmniBleDeviceInfo> GetScanSnapshotDevices(OmniBleScanSnapshot snapshot, OmniBleStatus* out_status) {
    if (out_status == nullptr) {
        return {};
    }

    size_t count = 0;
    *out_status = OmniBle_GetScanSnapshotDevices(snapshot, nullptr, &count);
    if (*out_status != OMNIBLE_STATUS_OK) {
        return {};
    }

    std::vector<OmniBleDeviceInfo> devices(count);
    if (count == 0) {
        return devices;
    }

    size_t capacity = devices.size();
    *out_status = OmniBle_GetScanSnapshotDevices(snapshot, devices.data(), &capacity);
    if (*out_status != OMNIBLE_STATUS_OK) {
        return {};
    }
    devices.resize(capacity);
    return devices;
}
/* Scan jitter under concurrent batch load can briefly miss a device that is
 * still advertising. One short rescan before rejecting the batch avoids
 * aborting the whole round on a transient snapshot gap. Mirrors the retry
 * rescan window used inside the native batch connect path. */
constexpr int kBatchSnapshotRescanTimeoutMs = 1500;


bool SelectSnapshotDevicesByAddress(const std::vector<OmniBleDeviceInfo>& devices,
                                    const std::vector<std::string>& addresses,
                                    std::vector<size_t>* selected_indices,
                                    std::string* error_message) {
    if (selected_indices == nullptr || error_message == nullptr || addresses.empty()) {
        return false;
    }

    selected_indices->clear();
    selected_indices->reserve(addresses.size());
    for (const std::string& address : addresses) {
        if (address.empty()) {
            *error_message = "Each batch device address must be non-empty.";
            return false;
        }

        const auto found = std::find_if(devices.begin(), devices.end(), [&address](const OmniBleDeviceInfo& device) {
            return address == device.device_address;
        });
        if (found == devices.end()) {
            *error_message = "The requested device address was not found in the scan snapshot: " + address;
            return false;
        }
        if (found->is_connectable == 0) {
            // The scan result lacked the connectable flag, but the device may
            // still accept a direct connection at its known address. Log a
            // diagnostic but do not reject the batch entry.
            __android_log_print(ANDROID_LOG_WARN, "OmniBle",
                "Device %s is not flagged connectable in the scan snapshot; attempting connection anyway.",
                address.c_str());
        }

        const size_t device_index = static_cast<size_t>(std::distance(devices.begin(), found));
        if (std::find(selected_indices->begin(), selected_indices->end(), device_index) != selected_indices->end()) {
            *error_message = "A batch device address was specified more than once: " + address;
            return false;
        }
        selected_indices->push_back(device_index);
    }
    return true;
}

jobject CreateJavaBatchProvisionResult(JNIEnv* env, const OmniBleBatchProvisionResult& result, jclass result_class,
                                       jmethodID result_ctor) {
    if (env == nullptr || result_class == nullptr || result_ctor == nullptr) {
        return nullptr;
    }

    jstring device_name = env->NewStringUTF(result.device.device_name);
    jstring device_address = env->NewStringUTF(result.device.device_address);
    jstring reason = env->NewStringUTF(result.reason);
    jstring ip_address = env->NewStringUTF(result.ip);
    if (device_name == nullptr || device_address == nullptr || reason == nullptr || ip_address == nullptr) {
        if (device_name != nullptr) env->DeleteLocalRef(device_name);
        if (device_address != nullptr) env->DeleteLocalRef(device_address);
        if (reason != nullptr) env->DeleteLocalRef(reason);
        if (ip_address != nullptr) env->DeleteLocalRef(ip_address);
        return nullptr;
    }

    jobject item = env->NewObject(
        result_class, result_ctor,
        static_cast<jint>(result.device_index), device_name, device_address,
        static_cast<jint>(result.state), static_cast<jint>(result.status), static_cast<jint>(result.wifi_result),
        reason, static_cast<jlong>(result.queue_elapsed_ms), static_cast<jlong>(result.connect_elapsed_ms),
        static_cast<jlong>(result.configure_elapsed_ms), static_cast<jlong>(result.ip_elapsed_ms),
        static_cast<jlong>(result.total_elapsed_ms), static_cast<jint>(result.ip_result), ip_address);
    env->DeleteLocalRef(device_name);
    env->DeleteLocalRef(device_address);
    env->DeleteLocalRef(reason);
    env->DeleteLocalRef(ip_address);
    return item;
}

jobject CreateBatchProvisionResponse(JNIEnv* env, OmniBleStatus status,
                                     const std::vector<OmniBleBatchProvisionResult>& results,
                                     const std::string& error_message) {
    if (env == nullptr) {
        return nullptr;
    }

    jclass response_class = env->FindClass("com/omnible/OmniBleBatchProvisionResponse");
    if (response_class == nullptr) {
        return nullptr;
    }
    jmethodID response_ctor = env->GetMethodID(
        response_class, "<init>", "(ILjava/util/List;Ljava/lang/String;)V");
    if (response_ctor == nullptr) {
        env->DeleteLocalRef(response_class);
        return nullptr;
    }

    jclass list_class = env->FindClass("java/util/ArrayList");
    if (list_class == nullptr) {
        env->DeleteLocalRef(response_class);
        return nullptr;
    }
    jmethodID list_ctor = env->GetMethodID(list_class, "<init>", "(I)V");
    jmethodID list_add = env->GetMethodID(list_class, "add", "(Ljava/lang/Object;)Z");
    if (list_ctor == nullptr || list_add == nullptr) {
        env->DeleteLocalRef(list_class);
        env->DeleteLocalRef(response_class);
        return nullptr;
    }
    jobject java_results = env->NewObject(list_class, list_ctor, static_cast<jint>(results.size()));
    if (java_results == nullptr) {
        env->DeleteLocalRef(list_class);
        env->DeleteLocalRef(response_class);
        return nullptr;
    }

    jclass result_class = env->FindClass("com/omnible/OmniBleBatchProvisionResult");
    if (result_class == nullptr) {
        env->DeleteLocalRef(java_results);
        env->DeleteLocalRef(list_class);
        env->DeleteLocalRef(response_class);
        return nullptr;
    }
    jmethodID result_ctor = env->GetMethodID(
        result_class, "<init>",
        "(ILjava/lang/String;Ljava/lang/String;IIILjava/lang/String;JJJJJILjava/lang/String;)V");
    if (result_ctor == nullptr) {
        env->DeleteLocalRef(result_class);
        env->DeleteLocalRef(java_results);
        env->DeleteLocalRef(list_class);
        env->DeleteLocalRef(response_class);
        return nullptr;
    }

    for (const OmniBleBatchProvisionResult& result : results) {
        jobject item = CreateJavaBatchProvisionResult(env, result, result_class, result_ctor);
        if (item == nullptr) {
            env->DeleteLocalRef(result_class);
            env->DeleteLocalRef(java_results);
            env->DeleteLocalRef(list_class);
            env->DeleteLocalRef(response_class);
            return nullptr;
        }

        env->CallBooleanMethod(java_results, list_add, item);
        env->DeleteLocalRef(item);
        if (env->ExceptionCheck()) {
            env->DeleteLocalRef(result_class);
            env->DeleteLocalRef(java_results);
            env->DeleteLocalRef(list_class);
            env->DeleteLocalRef(response_class);
            return nullptr;
        }
    }

    jstring java_error_message = env->NewStringUTF(error_message.c_str());
    if (java_error_message == nullptr) {
        env->DeleteLocalRef(result_class);
        env->DeleteLocalRef(java_results);
        env->DeleteLocalRef(list_class);
        env->DeleteLocalRef(response_class);
        return nullptr;
    }
    jobject response = env->NewObject(response_class, response_ctor, static_cast<jint>(status), java_results,
                                      java_error_message);
    env->DeleteLocalRef(java_error_message);
    env->DeleteLocalRef(result_class);
    env->DeleteLocalRef(java_results);
    env->DeleteLocalRef(list_class);
    env->DeleteLocalRef(response_class);
    return response;
}

}  // namespace

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void* reserved) {
    (void)reserved;
    // JNI_OnLoad has no Context yet. The native Android backend's Java bridge is
    // registered later by Java_com_omnible_OmniBleNative_nativeInitializeBridge,
    // which the Java/Kotlin wrapper calls once it has an Application Context.
    // The call only attaches the JVM; its status is an OmniBle code, not the JNI
    // version this function must return — returning it would fail the load.
    OmniBle_Android_InitializeJavaVM(vm);
    return JNI_VERSION_1_6;
}

// Called by OmniBleNative's static initializer with the Application Context.
// The vendor backend keeps its own JVM registry; this entry point only wires
// the self-developed native Android bridge.
extern "C" JNIEXPORT jint JNICALL
Java_com_omnible_OmniBleNative_nativeInitializeBridge(JNIEnv* env, jclass clazz, jobject context) {
    (void)clazz;
    if (env == nullptr || context == nullptr) {
        return static_cast<jint>(OMNIBLE_STATUS_INVALID_ARGUMENT);
    }
    JavaVM* vm = nullptr;
    if (env->GetJavaVM(&vm) != JNI_OK || vm == nullptr) {
        return static_cast<jint>(OMNIBLE_STATUS_OPERATION_FAILED);
    }
    const OmniBleStatus status = OmniBle_Android_InitializeJavaVM(vm);
    if (status != OMNIBLE_STATUS_OK && status != OMNIBLE_STATUS_NOT_CONFIGURED) {
        return static_cast<jint>(status);
    }
    return omnible::ble::RegisterAndroidBridge(env, context) != 0
               ? static_cast<jint>(OMNIBLE_STATUS_OK)
               : static_cast<jint>(OMNIBLE_STATUS_OPERATION_FAILED);
}

extern "C" JNIEXPORT jint JNICALL
Java_com_omnible_OmniBleNative_nativeInitialize(JNIEnv* env, jclass clazz) {
    (void)clazz;
    JavaVM* vm = nullptr;
    if (env == nullptr || env->GetJavaVM(&vm) != JNI_OK || vm == nullptr) {
        return static_cast<jint>(OMNIBLE_STATUS_OPERATION_FAILED);
    }
    return static_cast<jint>(OmniBle_Android_InitializeJavaVM(vm));
}
extern "C" JNIEXPORT void JNICALL
Java_com_omnible_OmniBleNative_nativeEnableDiagnostics(
    JNIEnv* env, jclass clazz, jstring log_file_path, jboolean enable_trace) {
    (void)clazz;
    const std::string path = (log_file_path != nullptr) ? JStringToStdString(env, log_file_path) : std::string();
    OmniBle_EnableDiagnostics(path.empty() ? nullptr : path.c_str(), enable_trace ? 1 : 0);
}


extern "C" JNIEXPORT jlong JNICALL
Java_com_omnible_OmniBleNative_nativeCreate(JNIEnv* env, jclass clazz) {
    (void)env;
    (void)clazz;

    OmniBleHandle handle = nullptr;
    if (OmniBle_Create(&handle) != OMNIBLE_STATUS_OK) {
        return 0;
    }
    return reinterpret_cast<jlong>(handle);
}

extern "C" JNIEXPORT void JNICALL
Java_com_omnible_OmniBleNative_nativeDestroy(JNIEnv* env, jclass clazz, jlong native_handle) {
    (void)env;
    (void)clazz;
    OmniBle_Destroy(ToHandle(native_handle));
}

extern "C" JNIEXPORT jint JNICALL
Java_com_omnible_OmniBleNative_nativeConnectByName(
    JNIEnv* env, jclass clazz, jlong native_handle, jstring device_name, jint timeout_ms) {
    (void)clazz;
    const std::string text = JStringToStdString(env, device_name);
    const OmniBleStatus status =
        OmniBle_ConnectByName(ToHandle(native_handle), text.c_str(), static_cast<int>(timeout_ms));
    return static_cast<jint>(status);
}

extern "C" JNIEXPORT jint JNICALL
Java_com_omnible_OmniBleNative_nativeConnectByAddress(
    JNIEnv* env, jclass clazz, jlong native_handle, jstring device_address, jint timeout_ms) {
    (void)clazz;
    const std::string text = JStringToStdString(env, device_address);
    const OmniBleStatus status =
        OmniBle_ConnectByAddress(ToHandle(native_handle), text.c_str(), static_cast<int>(timeout_ms));
    return static_cast<jint>(status);
}

extern "C" JNIEXPORT jint JNICALL
Java_com_omnible_OmniBleNative_nativeDisconnect(JNIEnv* env, jclass clazz, jlong native_handle) {
    (void)env;
    (void)clazz;
    return static_cast<jint>(OmniBle_Disconnect(ToHandle(native_handle)));
}

extern "C" JNIEXPORT jint JNICALL
Java_com_omnible_OmniBleNative_nativeIsConnected(JNIEnv* env, jclass clazz, jlong native_handle) {
    (void)env;
    (void)clazz;
    int connected = 0;
    const OmniBleStatus status = OmniBle_IsConnected(ToHandle(native_handle), &connected);
    return status == OMNIBLE_STATUS_OK ? static_cast<jint>(connected) : -1;
}

extern "C" JNIEXPORT jint JNICALL
Java_com_omnible_OmniBleNative_nativeGetMtu(JNIEnv* env, jclass clazz, jlong native_handle) {
    (void)env;
    (void)clazz;

    uint16_t mtu = 0;
    const OmniBleStatus status = OmniBle_GetMtu(ToHandle(native_handle), &mtu);
    RecordStatus(status);
    if (status != OMNIBLE_STATUS_OK) {
        return static_cast<jint>(-1);
    }

    return static_cast<jint>(mtu);
}

extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_omnible_OmniBleNative_nativeScanDevices(
    JNIEnv* env, jclass clazz, jlong native_handle, jint timeout_ms) {
    (void)clazz;

    OmniBleStatus status = OMNIBLE_STATUS_OK;
    std::vector<OmniBleDeviceInfo> devices =
        ScanDevices(ToHandle(native_handle), static_cast<int>(timeout_ms), &status);
    RecordStatus(status);
    if (status != OMNIBLE_STATUS_OK) {
        return nullptr;
    }

    jobjectArray result = ScanDevicesToJava(env, devices);
    if (result == nullptr) {
        // The native call succeeded but the Java objects could not be created
        // (allocation or class lookup failure). Reporting the stale OK status
        // would make the Kotlin wrapper return an empty successful scan.
        RecordStatus(OMNIBLE_STATUS_OPERATION_FAILED);
    }
    return result;
}

extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_omnible_OmniBleNative_nativeScanDevicesRealtime(
    JNIEnv* env, jclass clazz, jlong native_handle, jint timeout_ms, jobject callback) {
    (void)clazz;

    if (callback == nullptr) {
        RecordStatus(OMNIBLE_STATUS_INVALID_ARGUMENT);
        return nullptr;
    }

    JavaVM* vm = nullptr;
    if (env->GetJavaVM(&vm) != JNI_OK || vm == nullptr) {
        RecordStatus(OMNIBLE_STATUS_OPERATION_FAILED);
        return nullptr;
    }

    jclass callback_class = env->GetObjectClass(callback);
    if (callback_class == nullptr) {
        RecordStatus(OMNIBLE_STATUS_OPERATION_FAILED);
        return nullptr;
    }

    jmethodID callback_method = env->GetMethodID(
        callback_class, "onScanResult", "(Lcom/omnible/OmniBleScanDevice;I)V");
    if (callback_method == nullptr) {
        env->DeleteLocalRef(callback_class);
        RecordStatus(OMNIBLE_STATUS_OPERATION_FAILED);
        return nullptr;
    }

    jclass device_class_local = env->FindClass("com/omnible/OmniBleScanDevice");
    if (device_class_local == nullptr) {
        env->DeleteLocalRef(callback_class);
        RecordStatus(OMNIBLE_STATUS_OPERATION_FAILED);
        return nullptr;
    }

    jmethodID device_ctor = env->GetMethodID(device_class_local, "<init>", "(Ljava/lang/String;Ljava/lang/String;IZ)V");
    if (device_ctor == nullptr) {
        env->DeleteLocalRef(device_class_local);
        env->DeleteLocalRef(callback_class);
        RecordStatus(OMNIBLE_STATUS_OPERATION_FAILED);
        return nullptr;
    }

    JniRealtimeScanContext context;
    context.vm = vm;
    context.callback = env->NewGlobalRef(callback);
    context.device_class = static_cast<jclass>(env->NewGlobalRef(device_class_local));
    context.callback_method = callback_method;
    context.device_ctor = device_ctor;
    env->DeleteLocalRef(device_class_local);
    env->DeleteLocalRef(callback_class);

    if (context.callback == nullptr || context.device_class == nullptr) {
        ReleaseRealtimeScanContext(env, &context);
        RecordStatus(OMNIBLE_STATUS_OPERATION_FAILED);
        return nullptr;
    }

    OmniBleDeviceInfo* devices = nullptr;
    size_t device_count = 0;
    const OmniBleStatus status = OmniBle_ScanDevicesRealtime(
        ToHandle(native_handle),
        static_cast<int>(timeout_ms),
        RealtimeScanResultCallback,
        &context,
        &devices,
        &device_count);
    ReleaseRealtimeScanContext(env, &context);
    RecordStatus(status);
    if (status != OMNIBLE_STATUS_OK) {
        OmniBle_FreeMemory(devices);
        return nullptr;
    }

    jobjectArray result = ScanDevicesToJava(env, devices, device_count);
    OmniBle_FreeMemory(devices);
    if (result == nullptr) {
        RecordStatus(OMNIBLE_STATUS_OPERATION_FAILED);
    }
    return result;
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_com_omnible_OmniBleNative_nativeRead(
    JNIEnv* env, jclass clazz, jlong native_handle, jstring service_uuid, jstring characteristic_uuid) {
    (void)clazz;

    const std::string service = JStringToStdString(env, service_uuid);
    const std::string characteristic = JStringToStdString(env, characteristic_uuid);

    uint8_t* data = nullptr;
    size_t data_size = 0;
    const OmniBleStatus status =
        OmniBle_Read(ToHandle(native_handle), service.c_str(), characteristic.c_str(), &data, &data_size);
    RecordStatus(status);
    if (status != OMNIBLE_STATUS_OK) {
        return nullptr;
    }

    jbyteArray result = env->NewByteArray(static_cast<jsize>(data_size));
    if (result == nullptr) {
        OmniBle_FreeMemory(data);
        RecordStatus(OMNIBLE_STATUS_OPERATION_FAILED);
        return nullptr;
    }
    if (data_size > 0) {
        env->SetByteArrayRegion(result, 0, static_cast<jsize>(data_size), reinterpret_cast<const jbyte*>(data));
    }

    OmniBle_FreeMemory(data);
    return result;
}

extern "C" JNIEXPORT jint JNICALL
Java_com_omnible_OmniBleNative_nativeWriteRequest(
    JNIEnv* env, jclass clazz, jlong native_handle, jstring service_uuid, jstring characteristic_uuid,
    jbyteArray payload) {
    (void)clazz;

    const std::string service = JStringToStdString(env, service_uuid);
    const std::string characteristic = JStringToStdString(env, characteristic_uuid);
    std::vector<uint8_t> bytes = JByteArrayToVector(env, payload);

    return static_cast<jint>(OmniBle_WriteRequest(
        ToHandle(native_handle), service.c_str(), characteristic.c_str(), bytes.empty() ? nullptr : bytes.data(),
        bytes.size()));
}

extern "C" JNIEXPORT jint JNICALL
Java_com_omnible_OmniBleNative_nativeWriteCommand(
    JNIEnv* env, jclass clazz, jlong native_handle, jstring service_uuid, jstring characteristic_uuid,
    jbyteArray payload) {
    (void)clazz;

    const std::string service = JStringToStdString(env, service_uuid);
    const std::string characteristic = JStringToStdString(env, characteristic_uuid);
    std::vector<uint8_t> bytes = JByteArrayToVector(env, payload);

    return static_cast<jint>(OmniBle_WriteCommand(
        ToHandle(native_handle), service.c_str(), characteristic.c_str(), bytes.empty() ? nullptr : bytes.data(),
        bytes.size()));
}

extern "C" JNIEXPORT jobject JNICALL
Java_com_omnible_OmniBleNative_nativeConfigureWifi(
    JNIEnv* env, jclass clazz, jlong native_handle, jstring ssid, jstring password, jint timeout_ms) {
    (void)clazz;

    const std::string wifi_ssid = JStringToStdString(env, ssid);
    const std::string wifi_password = JStringToStdString(env, password);

    OmniBleWifiConfigResponse response{};
    const OmniBleStatus status = OmniBle_ConfigureWifi(
        ToHandle(native_handle), wifi_ssid.c_str(), wifi_password.c_str(), static_cast<int>(timeout_ms), &response);
    RecordStatus(status);
    if (status != OMNIBLE_STATUS_OK) {
        return nullptr;
    }

    jobject result = CreateWifiConfigResponse(env, response);
    if (result == nullptr) {
        RecordStatus(OMNIBLE_STATUS_OPERATION_FAILED);
    }
    return result;
}

extern "C" JNIEXPORT jobject JNICALL
Java_com_omnible_OmniBleNative_nativeScanWifi(
    JNIEnv* env, jclass clazz, jlong native_handle, jstring ssid_prefix, jint scan_time_seconds,
    jint fragment_size, jint timeout_ms) {
    (void)clazz;

    if (scan_time_seconds < 1 || scan_time_seconds > 60) {
        RecordStatus(OMNIBLE_STATUS_INVALID_ARGUMENT);
        return CreateWifiScanResponse(
            env, OMNIBLE_STATUS_INVALID_ARGUMENT, nullptr, 0, 0,
            "The Wi-Fi scan time must be between 1 and 60 seconds.");
    }
    if (fragment_size < 8 || fragment_size > 509) {
        RecordStatus(OMNIBLE_STATUS_INVALID_ARGUMENT);
        return CreateWifiScanResponse(
            env, OMNIBLE_STATUS_INVALID_ARGUMENT, nullptr, 0, 0,
            "The Wi-Fi scan fragment size must be between 8 and 509 bytes.");
    }

    const std::string prefix = JStringToStdString(env, ssid_prefix);
    OmniBleWifiScanResult* results = nullptr;
    size_t result_count = 0;
    uint8_t device_status_code = 0;
    const OmniBleStatus status = OmniBle_ScanWifi(
        ToHandle(native_handle), prefix.empty() ? nullptr : prefix.c_str(),
        static_cast<uint16_t>(scan_time_seconds), static_cast<uint16_t>(fragment_size),
        static_cast<int>(timeout_ms), &results, &result_count, &device_status_code);
    RecordStatus(status);

    jobject response = CreateWifiScanResponse(env, status, results, result_count, device_status_code);
    OmniBle_FreeMemory(results);
    if (response == nullptr) {
        RecordStatus(OMNIBLE_STATUS_OPERATION_FAILED);
    }
    return response;
}

extern "C" JNIEXPORT jobject JNICALL
Java_com_omnible_OmniBleNative_nativeRequestIp(
    JNIEnv* env, jclass clazz, jlong native_handle, jint timeout_ms) {
    (void)clazz;

    OmniBleIpResponse response{};
    const OmniBleStatus status =
        OmniBle_RequestIp(ToHandle(native_handle), static_cast<int>(timeout_ms), &response);
    RecordStatus(status);
    if (status != OMNIBLE_STATUS_OK) {
        return nullptr;
    }

    jobject result = CreateIpResponse(env, response);
    if (result == nullptr) {
        RecordStatus(OMNIBLE_STATUS_OPERATION_FAILED);
    }
    return result;
}

extern "C" JNIEXPORT jobject JNICALL
Java_com_omnible_OmniBleNative_nativeProvisionWifiBatchWithProgress(
    JNIEnv* env, jclass clazz, jobjectArray device_addresses, jstring ssid, jstring password, jint scan_timeout_ms,
    jint connection_limit, jobject progress_callback) {
    (void)clazz;

    const std::vector<std::string> addresses = JObjectArrayToStringVector(env, device_addresses);
    const std::string wifi_ssid = JStringToStdString(env, ssid);
    const std::string wifi_password = JStringToStdString(env, password);
    if (addresses.empty() || wifi_ssid.empty()) {
        RecordStatus(OMNIBLE_STATUS_INVALID_ARGUMENT);
        return CreateBatchProvisionResponse(
            env, OMNIBLE_STATUS_INVALID_ARGUMENT, {},
            addresses.empty() ? "At least one device address is required." : "The Wi-Fi SSID must be non-empty.");
    }

    OmniBleScanSnapshot snapshot = nullptr;
    OmniBleStatus status = OmniBle_CreateScanSnapshot(static_cast<int>(scan_timeout_ms), &snapshot);
    if (status != OMNIBLE_STATUS_OK) {
        RecordStatus(status);
        return CreateBatchProvisionResponse(env, status, {}, "Failed to create the BLE scan snapshot.");
    }

    std::vector<OmniBleDeviceInfo> devices = GetScanSnapshotDevices(snapshot, &status);
    if (status != OMNIBLE_STATUS_OK) {
        OmniBle_DestroyScanSnapshot(snapshot);
        RecordStatus(status);
        return CreateBatchProvisionResponse(env, status, {}, "Failed to retrieve devices from the BLE scan snapshot.");
    }

    std::vector<size_t> selected_indices;
    std::string error_message;
    if (!SelectSnapshotDevicesByAddress(devices, addresses, &selected_indices, &error_message)) {
        // Transient scan jitter: one bounded rescan pass before giving up.
        size_t refreshed_count = 0;
        size_t missing_count = 0;
        const OmniBleStatus rescan_status = OmniBle_RefreshScanSnapshot(
            snapshot, kBatchSnapshotRescanTimeoutMs, &refreshed_count, &missing_count);
        if (rescan_status == OMNIBLE_STATUS_OK) {
            devices = GetScanSnapshotDevices(snapshot, &status);
            if (status == OMNIBLE_STATUS_OK &&
                SelectSnapshotDevicesByAddress(devices, addresses, &selected_indices, &error_message)) {
                // Rescan recovered the missing device(s); continue with the batch.
            } else {
                OmniBle_DestroyScanSnapshot(snapshot);
                RecordStatus(OMNIBLE_STATUS_DEVICE_NOT_FOUND);
                return CreateBatchProvisionResponse(env, OMNIBLE_STATUS_DEVICE_NOT_FOUND, {}, error_message);
            }
        } else {
            OmniBle_DestroyScanSnapshot(snapshot);
            RecordStatus(OMNIBLE_STATUS_DEVICE_NOT_FOUND);
            return CreateBatchProvisionResponse(env, OMNIBLE_STATUS_DEVICE_NOT_FOUND, {}, error_message);
        }
    }

    OmniBleBatchProvisionRequest request{};
    request.device_indices = selected_indices.data();
    request.device_count = selected_indices.size();
    request.ssid = wifi_ssid.c_str();
    request.password = wifi_password.c_str();
    request.connection_limit = static_cast<size_t>(connection_limit);

    BatchProvisionCollector collector;
    if (!InitializeBatchProvisionProgressContext(env, progress_callback, &collector)) {
        OmniBle_DestroyScanSnapshot(snapshot);
        RecordStatus(OMNIBLE_STATUS_OPERATION_FAILED);
        return CreateBatchProvisionResponse(
            env, OMNIBLE_STATUS_OPERATION_FAILED, {}, "Failed to initialize the batch provisioning progress callback.");
    }
    std::vector<OmniBleBatchProvisionResult> terminal_results(selected_indices.size());
    size_t terminal_result_count = terminal_results.size();
    status = OmniBle_ProvisionWifiBatch(
        snapshot, &request, terminal_results.data(), &terminal_result_count, CollectBatchProvisionResult, &collector);
    OmniBle_DestroyScanSnapshot(snapshot);
    terminal_results.resize(terminal_result_count);

    if (status != OMNIBLE_STATUS_OK && terminal_results.empty()) {
        error_message = "The batch provisioning operation did not return a device result.";
    }
    RecordStatus(status);
    jobject response = CreateBatchProvisionResponse(env, status, terminal_results, error_message);
    ReleaseBatchProvisionProgressContext(env, &collector);
    return response;
}

extern "C" JNIEXPORT jobject JNICALL
Java_com_omnible_OmniBleNative_nativeProvisionWifiBatch(
    JNIEnv* env, jclass clazz, jobjectArray device_addresses, jstring ssid, jstring password, jint scan_timeout_ms,
    jint connection_limit) {
    return Java_com_omnible_OmniBleNative_nativeProvisionWifiBatchWithProgress(
        env, clazz, device_addresses, ssid, password, scan_timeout_ms, connection_limit, nullptr);
}

extern "C" JNIEXPORT jint JNICALL
Java_com_omnible_OmniBleNative_nativeSyncWristBluetoothNames(
    JNIEnv* env, jclass clazz, jlong native_handle, jobjectArray device_names) {
    (void)clazz;

    std::vector<std::string> names = JObjectArrayToStringVector(env, device_names);
    std::vector<const char*> name_ptrs;
    name_ptrs.reserve(names.size());
    for (const std::string& name : names) {
        name_ptrs.push_back(name.c_str());
    }

    return static_cast<jint>(OmniBle_SyncWristBluetoothNames(
        ToHandle(native_handle), name_ptrs.empty() ? nullptr : name_ptrs.data(), name_ptrs.size()));
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_omnible_OmniBleNative_nativeGetLastError(JNIEnv* env, jclass clazz, jlong native_handle) {
    (void)clazz;

    size_t required_size = 0;
    OmniBle_GetLastError(ToHandle(native_handle), nullptr, 0, &required_size);
    if (required_size <= 1) {
        return env->NewStringUTF("");
    }

    std::vector<char> buffer(required_size, '\0');
    const OmniBleStatus status =
        OmniBle_GetLastError(ToHandle(native_handle), buffer.data(), buffer.size(), &required_size);
    if (status != OMNIBLE_STATUS_OK) {
        return env->NewStringUTF("");
    }

    return env->NewStringUTF(buffer.data());
}

// Returns the status of the most recent object-returning call made on this
// thread and clears it, so a null result can be reported with its real cause.
extern "C" JNIEXPORT jint JNICALL
Java_com_omnible_OmniBleNative_nativeTakeLastOperationStatus(JNIEnv* env, jclass clazz) {
    (void)env;
    (void)clazz;
    const jint status = g_last_operation_status;
    g_last_operation_status = static_cast<jint>(OMNIBLE_STATUS_OK);
    return status;
}

#include "OmniBleAndroidBridge.h"

#include "platform/android/AndroidSupport.h"

#include <android/log.h>
#include <jni.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace omnible { namespace ble {

namespace {

const char kBleBridgeClass[] = "com/orbbec/obsensor/omnible/OmniBleBridge";
const std::chrono::milliseconds kScanStopTimeout(2000);
// The ATT MTU exchange is one round trip. A peer that has not answered within
// this window is treated as one that will not answer at all.
const std::chrono::milliseconds kMtuTimeout(3000);
// A failed connect usually clears once the Android stack has dropped the stale
// GATT object. The vendor backend pauses briefly between its two attempts.
const std::chrono::milliseconds kConnectRetryDelay(200);
// BluetoothGatt.CONNECTION_PRIORITY_HIGH: request a low-latency interval after
// connecting, matching the vendor backend's Android connection policy.
const int kConnectionPriorityHigh = 1;

struct JniRefs {
    jclass bridge_class = nullptr;
    jmethodID constructor = nullptr;
    jmethodID is_available = nullptr;
    jmethodID start_scan = nullptr;
    jmethodID stop_scan = nullptr;
    jmethodID connect = nullptr;
    jmethodID disconnect = nullptr;
    jmethodID discover_services = nullptr;
    jmethodID read = nullptr;
    jmethodID write = nullptr;
    jmethodID subscribe = nullptr;
    jmethodID unsubscribe = nullptr;
    jmethodID request_mtu = nullptr;
    jmethodID request_priority = nullptr;
};

JavaVM* g_vm = nullptr;
jobject g_context = nullptr;
jobject g_bridge = nullptr;
JniRefs g_refs;
std::mutex g_mutex;
std::string g_error;

// A request is identified by a token minted on the calling thread. The Java
// bridge echoes the token back on every event, so two threads (for example a
// read and a write on different peripherals) never consume each other's reply.
std::mutex g_request_mutex;
std::condition_variable g_request_ready;

struct PendingCall {
    std::mutex mutex;
    std::condition_variable ready;
    bool done = false;
    int code = -1;
    // Set for GATT calls so a disconnect can fail exactly the calls that belong
    // to the lost link instead of leaving them to time out.
    std::string address;
    std::string payload;
    std::vector<std::uint8_t> value;
};

std::map<long, std::shared_ptr<PendingCall> > g_pending_calls;
long g_next_token = 1;

// Scan state. The Java bridge scans asynchronously and reports every result;
// the C API decides how long to scan by calling StopScan after its own window,
// exactly like the Windows and Linux adapters.
std::mutex g_scan_mutex;
std::condition_variable g_scan_stopped_ready;
bool g_scan_active = false;
bool g_scan_stopped = false;
long g_scan_token = 0;
AndroidScanEventCallback g_scan_callback;
std::vector<DeviceInfo> g_scan_results;

// Connection state per address, updated from the Java connection callbacks so
// IsConnected reflects a remote drop instead of the last successful connect.
std::mutex g_connection_mutex;
std::map<std::string, bool> g_connection_state;

// Notification callbacks are registered per characteristic key.
std::mutex g_notify_mutex;
std::map<std::string, ValueCallback> g_notify_callbacks;

JNIEnv* Attach(JNIEnv** detach) {
    *detach = nullptr;
    if (g_vm == nullptr) return nullptr;
    JNIEnv* env = nullptr;
    if (g_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK) return env;
    if (g_vm->AttachCurrentThread(&env, nullptr) != JNI_OK) return nullptr;
    *detach = env;
    return env;
}

void Detach(JNIEnv* env) {
    if (env != nullptr) g_vm->DetachCurrentThread();
}

// Caller must hold g_mutex; used from paths that already took it (std::mutex is
// not recursive, so SetError() would deadlock there).
void SetErrorLocked(const std::string& message) {
    g_error = message;
    __android_log_print(ANDROID_LOG_ERROR, "OmniBle", "%s", message.c_str());
}

void SetError(const std::string& message) {
    std::lock_guard<std::mutex> lock(g_mutex);
    SetErrorLocked(message);
}

std::string LastError() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_error;
}

std::string JStringToStd(JNIEnv* env, jstring text) {
    if (env == nullptr || text == nullptr) return std::string();
    const char* chars = env->GetStringUTFChars(text, nullptr);
    if (chars == nullptr) return std::string();
    const std::string result(chars);
    env->ReleaseStringUTFChars(text, chars);
    return result;
}

std::vector<std::string> Split(const std::string& value, char separator) {
    std::vector<std::string> parts;
    std::string current;
    for (std::size_t index = 0; index < value.size(); ++index) {
        if (value[index] == separator) {
            parts.push_back(current);
            current.clear();
        } else {
            current.push_back(value[index]);
        }
    }
    parts.push_back(current);
    return parts;
}

// Layout produced by OmniBleBridge.reportScan: address|name|rssi|connectable.
// Field 3 is the connectable flag — "new versus updated" is carried by the
// action name instead. Reading it as anything else silently marks every device
// non-connectable, which is invisible until a caller tries to connect.
DeviceInfo ParseScan(const std::string& payload) {
    const std::vector<std::string> fields = Split(payload, '|');
    DeviceInfo info;
    if (fields.size() < 4) return info;
    info.address = android_support::FormatAddress(fields[0]);
    if (info.address.empty()) info.address = fields[0];
    info.id = info.address;
    info.name = fields[1];
    info.rssi = static_cast<std::int16_t>(std::strtol(fields[2].c_str(), nullptr, 10));
    info.connectable = fields[3] == "1";
    info.address_type = AddressType::Public;
    return info;
}

std::string NotificationKey(const std::string& address, const std::string& service_uuid,
                            const std::string& characteristic_uuid) {
    return address + "/" + android_support::NormalizeUuid(service_uuid) + "/" +
           android_support::NormalizeUuid(characteristic_uuid);
}

std::shared_ptr<PendingCall> RegisterPending(long* token) {
    std::lock_guard<std::mutex> lock(g_request_mutex);
    const long value = g_next_token++;
    std::shared_ptr<PendingCall> pending = std::make_shared<PendingCall>();
    g_pending_calls[value] = pending;
    if (token != nullptr) *token = value;
    return pending;
}

std::shared_ptr<PendingCall> RegisterPendingForAddress(long* token, const std::string& address) {
    std::shared_ptr<PendingCall> pending = RegisterPending(token);
    pending->address = address;
    return pending;
}

void ReleasePending(long token) {
    std::lock_guard<std::mutex> lock(g_request_mutex);
    g_pending_calls.erase(token);
}

bool WaitForPending(const std::shared_ptr<PendingCall>& pending, int timeout_ms, int* code,
                    std::string* payload, std::vector<std::uint8_t>* value) {
    if (!pending) return false;
    std::unique_lock<std::mutex> lock(pending->mutex);
    if (!pending->ready.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                                 [&pending] { return pending->done; })) {
        return false;
    }
    if (code != nullptr) *code = pending->code;
    if (payload != nullptr) *payload = pending->payload;
    if (value != nullptr) *value = pending->value;
    return true;
}

std::shared_ptr<PendingCall> TakePending(long token) {
    std::lock_guard<std::mutex> lock(g_request_mutex);
    std::map<long, std::shared_ptr<PendingCall> >::iterator found = g_pending_calls.find(token);
    if (found == g_pending_calls.end()) return std::shared_ptr<PendingCall>();
    return found->second;
}

void CompletePending(const std::shared_ptr<PendingCall>& pending, int code, const std::string& payload = std::string()) {
    if (!pending) return;
    std::lock_guard<std::mutex> lock(pending->mutex);
    pending->code = code;
    pending->payload = payload;
    pending->done = true;
    pending->ready.notify_all();
}

// Fails every call queued for one link after it drops. A device that vanished
// cannot answer, so waiting out the full business timeout would only delay the
// error; notifications are dropped at the same time.
void FailPendingForAddress(const std::string& address) {
    std::vector<std::shared_ptr<PendingCall> > matches;
    {
        std::lock_guard<std::mutex> lock(g_request_mutex);
        for (std::map<long, std::shared_ptr<PendingCall> >::iterator it = g_pending_calls.begin();
             it != g_pending_calls.end(); ++it) {
            if (it->second->address == address) matches.push_back(it->second);
        }
    }
    for (std::size_t index = 0; index < matches.size(); ++index) {
        CompletePending(matches[index], -1, "The Android BLE link disconnected.");
    }
    std::lock_guard<std::mutex> lock(g_notify_mutex);
    const std::string prefix = address + "/";
    for (std::map<std::string, ValueCallback>::iterator it = g_notify_callbacks.begin();
         it != g_notify_callbacks.end();) {
        if (it->first.compare(0, prefix.size(), prefix) == 0) {
            it = g_notify_callbacks.erase(it);
        } else {
            ++it;
        }
    }
}

// Java bridge calls must return through the native BLE status path. Leaving a
// pending exception on the attached thread makes later JNI calls fail CheckJNI
// and can surface as an unrelated Java crash.
bool ClearPendingJniException(JNIEnv* env) {
    if (env == nullptr || !env->ExceptionCheck()) return false;
    env->ExceptionClear();
    return true;
}

jstring NewJavaString(JNIEnv* env, const std::string& text) {
    jstring result = env->NewStringUTF(text.c_str());
    return ClearPendingJniException(env) ? nullptr : result;
}

// A missed GetMethodID leaves NoSuchMethodError pending; a following JNI call
// would abort under CheckJNI, so the miss is cleared before the next lookup.
jmethodID LookupMethod(JNIEnv* env, jclass clazz, const char* name, const char* signature) {
    if (env == nullptr || clazz == nullptr) return nullptr;
    jmethodID method = env->GetMethodID(clazz, name, signature);
    if (method == nullptr) ClearPendingJniException(env);
    return method;
}

// The bridge's GATT entry points take java.util.UUID, not the textual form.
// GetMethodID matches on the signature alone, so handing it a jstring stays
// undetected until the call itself, where CheckJNI aborts the process. Malformed
// text is reported as null so the caller can turn it into a status code.
jobject MakeUuid(JNIEnv* env, const std::string& text) {
    if (env == nullptr) return nullptr;
    jclass uuid_class = env->FindClass("java/util/UUID");
    if (uuid_class == nullptr) {
        ClearPendingJniException(env);
        return nullptr;
    }
    jmethodID from_string =
        env->GetStaticMethodID(uuid_class, "fromString", "(Ljava/lang/String;)Ljava/util/UUID;");
    if (from_string == nullptr) {
        ClearPendingJniException(env);
        env->DeleteLocalRef(uuid_class);
        return nullptr;
    }
    jstring java_text = NewJavaString(env, text);
    if (java_text == nullptr) {
        env->DeleteLocalRef(uuid_class);
        return nullptr;
    }
    jobject uuid = env->CallStaticObjectMethod(uuid_class, from_string, java_text);
    const bool java_exception = ClearPendingJniException(env);
    env->DeleteLocalRef(java_text);
    env->DeleteLocalRef(uuid_class);
    if (java_exception) {
        // UUID.fromString raises IllegalArgumentException on malformed text.
        return nullptr;
    }
    return uuid;
}

// Holds the local references of one bridge call and releases them on scope exit.
// The UUID-taking entry points have two early exits and three references to
// drop, and a missed release is invisible until the local reference table
// overflows. Complete() is the guard that must run before any Call*Method:
// passing null where an object is expected aborts under CheckJNI.
class LocalRefs {
public:
    explicit LocalRefs(JNIEnv* env) : env_(env) {}

    LocalRefs(const LocalRefs&) = delete;
    LocalRefs& operator=(const LocalRefs&) = delete;

    ~LocalRefs() { Release(); }

    void Add(jobject ref) { refs_.push_back(ref); }

    bool Complete() const {
        for (std::size_t index = 0; index < refs_.size(); ++index) {
            if (refs_[index] == nullptr) return false;
        }
        return true;
    }

    jobject At(std::size_t index) const { return refs_[index]; }

    // Frees the references and empties the list. Each call site runs this before
    // detaching its thread: a JNIEnv is only valid while its thread is attached,
    // so a destructor firing after the detach could not safely free anything.
    void Release() {
        if (env_ != nullptr) {
            for (std::vector<jobject>::reverse_iterator it = refs_.rbegin(); it != refs_.rend(); ++it) {
                if (*it != nullptr) env_->DeleteLocalRef(*it);
            }
        }
        refs_.clear();
    }

private:
    JNIEnv* env_;
    std::vector<jobject> refs_;
};

bool LoadRefs(JNIEnv* env) {
    ClearPendingJniException(env);
    // FindClass returns null *and* leaves ClassNotFoundException pending when the
    // class is not in the APK. NewGlobalRef on that null result aborts the
    // process under CheckJNI, so the miss is handled before the ref is promoted —
    // a missing bridge class must degrade to a status code, never a crash.
    jclass local_class = env->FindClass(kBleBridgeClass);
    if (local_class == nullptr || env->ExceptionCheck()) {
        ClearPendingJniException(env);
        return false;
    }
    g_refs.bridge_class = static_cast<jclass>(env->NewGlobalRef(local_class));
    env->DeleteLocalRef(local_class);
    if (g_refs.bridge_class == nullptr) {
        ClearPendingJniException(env);
        return false;
    }
    g_refs.constructor = LookupMethod(env, g_refs.bridge_class, "<init>", "(Landroid/content/Context;)V");
    g_refs.is_available = LookupMethod(env, g_refs.bridge_class, "isAvailable", "()Z");
    g_refs.start_scan = LookupMethod(env, g_refs.bridge_class, "startScan", "(J)I");
    g_refs.stop_scan = LookupMethod(env, g_refs.bridge_class, "stopScan", "(J)V");
    g_refs.connect = LookupMethod(env, g_refs.bridge_class, "connect", "(JLjava/lang/String;Z)I");
    g_refs.disconnect = LookupMethod(env, g_refs.bridge_class, "disconnect", "(Ljava/lang/String;)V");
    g_refs.discover_services = LookupMethod(env, g_refs.bridge_class, "discoverServices", "(JLjava/lang/String;)V");
    g_refs.read = LookupMethod(env, g_refs.bridge_class, "read",
                               "(JLjava/lang/String;Ljava/util/UUID;Ljava/util/UUID;)I");
    g_refs.write = LookupMethod(env, g_refs.bridge_class, "write",
                                "(JLjava/lang/String;Ljava/util/UUID;Ljava/util/UUID;[BZ)I");
    g_refs.subscribe = LookupMethod(env, g_refs.bridge_class, "subscribe",
                                    "(JLjava/lang/String;Ljava/util/UUID;Ljava/util/UUID;Z)I");
    g_refs.unsubscribe = LookupMethod(env, g_refs.bridge_class, "unsubscribe",
                                      "(Ljava/lang/String;Ljava/util/UUID;Ljava/util/UUID;)V");
    g_refs.request_mtu = LookupMethod(env, g_refs.bridge_class, "requestMtu",
                                      "(JLjava/lang/String;I)I");
    g_refs.request_priority = LookupMethod(env, g_refs.bridge_class, "requestConnectionPriority",
                                           "(Ljava/lang/String;I)I");
    return g_refs.constructor != nullptr && g_refs.is_available != nullptr &&
           g_refs.start_scan != nullptr && g_refs.connect != nullptr;
}

}  // namespace

extern "C" JNIEXPORT void JNICALL
Java_com_orbbec_obsensor_omnible_OmniBleBridge_nativeEvent(JNIEnv* env, jclass, jlong token, jstring action,
                                                    jstring payload) {
    const std::string action_text = JStringToStd(env, action);
    const std::string payload_text = JStringToStd(env, payload);

    __android_log_print(ANDROID_LOG_DEBUG, "OmniBleNativeBridge",
                        "nativeEvent token=%ld action=%s payloadLength=%zu", token,
                        action_text.c_str(), payload_text.size());

    if (action_text == "found" || action_text == "updated") {
        const DeviceInfo info = ParseScan(payload_text);
        if (info.address.empty()) return;
        const bool is_new = action_text == "found";
        AndroidScanEventCallback callback;
        {
            std::lock_guard<std::mutex> lock(g_scan_mutex);
            if (!g_scan_active || token != g_scan_token) return;
            bool replaced = false;
            // Replace an existing entry with the same address so an updated RSSI
            // does not create a duplicate device.
            for (std::size_t index = 0; index < g_scan_results.size(); ++index) {
                if (g_scan_results[index].address == info.address) {
                    g_scan_results[index] = info;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) g_scan_results.push_back(info);
            callback = g_scan_callback;
        }
        if (callback) {
            try {
                callback(info, is_new);
            } catch (...) {
            }
        }
        return;
    }
    if (action_text == "stopped") {
        std::lock_guard<std::mutex> lock(g_scan_mutex);
        if (token == g_scan_token) {
            g_scan_active = false;
            g_scan_stopped = true;
            g_scan_stopped_ready.notify_all();
        }
        return;
    }
    if (action_text == "error") {
        SetError(payload_text.empty() ? std::string("Android BLE bridge reported an error.")
                                      : payload_text);
        std::shared_ptr<PendingCall> pending = TakePending(token);
        CompletePending(pending, 1, payload_text);
        {
            std::lock_guard<std::mutex> lock(g_scan_mutex);
            if (token == g_scan_token) {
                g_scan_active = false;
                g_scan_stopped = true;
                g_scan_stopped_ready.notify_all();
                g_scan_callback = AndroidScanEventCallback();
            }
        }
        return;
    }
    if (action_text == "disconnected") {
        // Payload is "status|address"; the address is what identifies the link.
        const std::size_t separator = payload_text.find('|');
        const std::string address = separator == std::string::npos ? std::string()
                                                                   : payload_text.substr(separator + 1);
        if (!address.empty()) {
            {
                std::lock_guard<std::mutex> lock(g_connection_mutex);
                g_connection_state[address] = false;
            }
            FailPendingForAddress(address);
        }
        return;
    }
    if (action_text == "connected") {
        // Payload is "status|address"; record the link only when it succeeded.
        const std::size_t separator = payload_text.find('|');
        const std::string status_text = separator == std::string::npos ? std::string("0") : payload_text.substr(0, separator);
        const std::string address = separator == std::string::npos ? std::string() : payload_text.substr(separator + 1);
        const int status = static_cast<int>(std::strtol(status_text.c_str(), nullptr, 10));
        if (!address.empty()) {
            std::lock_guard<std::mutex> lock(g_connection_mutex);
            g_connection_state[address] = status == 0;
        }
        CompletePending(TakePending(token), status);
        return;
    }

    std::shared_ptr<PendingCall> pending = TakePending(token);
    if (!pending) return;
    std::lock_guard<std::mutex> lock(pending->mutex);
    if (action_text == "services") {
        const std::size_t separator = payload_text.find('|');
        const std::string status_text = separator == std::string::npos ? payload_text : payload_text.substr(0, separator);
        const std::string body = separator == std::string::npos ? std::string() : payload_text.substr(separator + 1);
        pending->code = static_cast<int>(std::strtol(status_text.c_str(), nullptr, 10));
        pending->payload = body;
    } else if (action_text == "connected" || action_text == "write") {
        const std::size_t separator = payload_text.find('|');
        const std::string status_text = separator == std::string::npos ? std::string("0") : payload_text.substr(0, separator);
        pending->code = static_cast<int>(std::strtol(status_text.c_str(), nullptr, 10));
    } else if (action_text == "mtu") {
        // The negotiated MTU travels in the payload; the status decides whether
        // the caller may trust it.
        const std::size_t separator = payload_text.find('|');
        const std::string status_text = separator == std::string::npos ? std::string("0") : payload_text.substr(0, separator);
        pending->code = static_cast<int>(std::strtol(status_text.c_str(), nullptr, 10));
        pending->payload = separator == std::string::npos ? std::string() : payload_text.substr(separator + 1);
    } else {
        pending->code = 0;
        pending->payload = payload_text;
    }
    pending->done = true;
    pending->ready.notify_all();
}

extern "C" JNIEXPORT void JNICALL
Java_com_orbbec_obsensor_omnible_OmniBleBridge_nativeRead(JNIEnv* env, jclass, jlong token, jint status,
                                                   jbyteArray value) {
    std::vector<std::uint8_t> bytes;
    if (value != nullptr) {
        const jsize length = env->GetArrayLength(value);
        bytes.resize(static_cast<std::size_t>(length));
        if (length > 0) env->GetByteArrayRegion(value, 0, length, reinterpret_cast<jbyte*>(bytes.data()));
    }
    std::shared_ptr<PendingCall> pending = TakePending(token);
    if (!pending) return;
    std::lock_guard<std::mutex> lock(pending->mutex);
    pending->code = status;
    pending->value = bytes;
    pending->done = true;
    pending->ready.notify_all();
}

extern "C" JNIEXPORT void JNICALL
Java_com_orbbec_obsensor_omnible_OmniBleBridge_nativeNotify(JNIEnv* env, jclass, jlong, jstring address,
                                                     jstring characteristic, jbyteArray value) {
    const std::string address_text = JStringToStd(env, address);
    const std::string characteristic_text = JStringToStd(env, characteristic);
    std::vector<std::uint8_t> bytes;
    if (value != nullptr) {
        const jsize length = env->GetArrayLength(value);
        bytes.resize(static_cast<std::size_t>(length));
        if (length > 0) env->GetByteArrayRegion(value, 0, length, reinterpret_cast<jbyte*>(bytes.data()));
    }
    // Java does not send the service UUID in the notification callback. Match
    // every subscription for this address whose characteristic matches; the
    // backend keys subscriptions by service and characteristic, so scan all
    // candidates instead of silently dropping the payload.
    std::vector<ValueCallback> matches;
    const std::string characteristic_suffix =
        "/" + android_support::NormalizeUuid(characteristic_text);
    {
        std::lock_guard<std::mutex> lock(g_notify_mutex);
        for (std::map<std::string, ValueCallback>::iterator it = g_notify_callbacks.begin();
             it != g_notify_callbacks.end(); ++it) {
            const std::string::size_type key_size = it->first.size();
            const std::string::size_type suffix_size = characteristic_suffix.size();
            if (key_size < suffix_size) continue;
            if (it->first.compare(key_size - suffix_size, suffix_size, characteristic_suffix) != 0) continue;
            if (it->first.compare(0, address_text.size(), address_text) != 0) continue;
            matches.push_back(it->second);
        }
    }
    for (std::size_t index = 0; index < matches.size(); ++index) matches[index](bytes);
}

long RegisterAndroidBridge(JNIEnv* env, jobject context) {
    __android_log_print(ANDROID_LOG_DEBUG, "OmniBleNativeBridge",
                        "RegisterAndroidBridge enter");
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_bridge != nullptr) {
        __android_log_print(ANDROID_LOG_DEBUG, "OmniBleNativeBridge",
                            "RegisterAndroidBridge already registered");
        return 1;
    }
    if (env == nullptr || context == nullptr) return 0;
    env->GetJavaVM(&g_vm);
    if (!LoadRefs(env)) {
        ClearPendingJniException(env);
        SetErrorLocked("The Java BLE bridge class com.orbbec.obsensor.omnible.OmniBleBridge is not "
                       "available in this APK, so the Android backend cannot start.");
        return 0;
    }
    g_context = env->NewGlobalRef(context);
    const bool context_failed = ClearPendingJniException(env);
    if (g_context == nullptr || context_failed) {
        if (g_context != nullptr) env->DeleteGlobalRef(g_context);
        g_context = nullptr;
        SetErrorLocked("The Android Application Context could not be retained for the BLE bridge.");
        return 0;
    }
    jobject local_bridge = env->NewObject(g_refs.bridge_class, g_refs.constructor, g_context);
    const bool construction_failed = ClearPendingJniException(env);
    if (local_bridge == nullptr || construction_failed) {
        if (local_bridge != nullptr) env->DeleteLocalRef(local_bridge);
        env->DeleteGlobalRef(g_context);
        g_context = nullptr;
        SetErrorLocked("The Java BLE bridge could not be constructed with the Application Context.");
        return 0;
    }
    g_bridge = env->NewGlobalRef(local_bridge);
    const bool retain_failed = ClearPendingJniException(env);
    env->DeleteLocalRef(local_bridge);
    if (g_bridge == nullptr || retain_failed) {
        if (g_bridge != nullptr) env->DeleteGlobalRef(g_bridge);
        env->DeleteGlobalRef(g_context);
        g_bridge = nullptr;
        g_context = nullptr;
        SetErrorLocked("The Java BLE bridge could not be retained for the Android backend.");
        return 0;
    }
    __android_log_print(ANDROID_LOG_DEBUG, "OmniBleNativeBridge",
                        "RegisterAndroidBridge success");
    return 1;
}

void UnregisterAndroidBridge(JNIEnv* env) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (env == nullptr) return;
    if (g_bridge != nullptr) env->DeleteGlobalRef(g_bridge);
    if (g_context != nullptr) env->DeleteGlobalRef(g_context);
    g_bridge = nullptr;
    g_context = nullptr;
}

std::string AndroidBridgeLastError() { return LastError(); }

bool AndroidBridgeAvailable() {
    JNIEnv* detach = nullptr;
    JNIEnv* env = Attach(&detach);
    if (env == nullptr || g_bridge == nullptr || g_refs.is_available == nullptr) {
        Detach(detach);
        return false;
    }
    const bool result = env->CallBooleanMethod(g_bridge, g_refs.is_available) == JNI_TRUE;
    if (ClearPendingJniException(env)) {
        Detach(detach);
        return false;
    }
    Detach(detach);
    return result;
}

void AndroidBridgeStartScan(const AndroidScanEventCallback& callback, const OperationContext& context) {
    __android_log_print(ANDROID_LOG_DEBUG, "OmniBleNativeBridge",
                        "AndroidBridgeStartScan enter");
    context.Check();
    JNIEnv* detach = nullptr;
    JNIEnv* env = Attach(&detach);
    if (env == nullptr || g_bridge == nullptr || g_refs.start_scan == nullptr) {
        Detach(detach);
        throw BleError(ErrorCode::BluetoothUnavailable, "Android BLE bridge is not initialized.");
    }
    long token = 0;
    {
        std::lock_guard<std::mutex> lock(g_scan_mutex);
        if (g_scan_active) {
            Detach(detach);
            throw BleError(ErrorCode::Busy, "This Android bridge already owns a scan.");
        }
        token = g_next_token++;
        g_scan_token = token;
        g_scan_active = true;
        g_scan_stopped = false;
        g_scan_callback = callback;
        g_scan_results.clear();
    }
    const jint java_code = env->CallIntMethod(g_bridge, g_refs.start_scan, static_cast<jlong>(token));
    const int code = ClearPendingJniException(env) ? -1 : java_code;
    __android_log_print(ANDROID_LOG_DEBUG, "OmniBleNativeBridge",
                        "AndroidBridgeStartScan Java returned code=%d token=%ld", code, token);
    Detach(detach);
    if (code != 0) {
        std::lock_guard<std::mutex> lock(g_scan_mutex);
        if (g_scan_token == token) {
            g_scan_active = false;
            g_scan_stopped = true;
            g_scan_callback = AndroidScanEventCallback();
        }
        throw BleError(ErrorCode::BluetoothUnavailable, "Android BLE scan could not start.");
    }
}

void AndroidBridgeStopScan() {
    long token = 0;
    {
        std::lock_guard<std::mutex> lock(g_scan_mutex);
        if (!g_scan_active) {
            __android_log_print(ANDROID_LOG_DEBUG, "OmniBleNativeBridge",
                                "AndroidBridgeStopScan ignored: no active scan");
            return;
        }
        token = g_scan_token;
        // The callback must not be invoked after StopScan returns. Detaching it
        // here also releases the lambda's captures while the backend is still
        // alive; a late event finds no callback and is ignored.
        g_scan_callback = AndroidScanEventCallback();
    }

    JNIEnv* detach = nullptr;
    JNIEnv* env = Attach(&detach);
    bool stop_failed = false;
    if (env != nullptr && g_bridge != nullptr && g_refs.stop_scan != nullptr) {
        env->CallVoidMethod(g_bridge, g_refs.stop_scan, static_cast<jlong>(token));
        stop_failed = ClearPendingJniException(env);
    }
    Detach(detach);

    if (stop_failed) {
        {
            std::lock_guard<std::mutex> lock(g_scan_mutex);
            if (g_scan_token == token) {
                g_scan_active = false;
                g_scan_stopped = true;
            }
        }
        g_scan_stopped_ready.notify_all();
        __android_log_print(ANDROID_LOG_DEBUG, "OmniBleNativeBridge",
                            "AndroidBridgeStopScan Java call failed token=%ld", token);
        return;
    }

    std::unique_lock<std::mutex> lock(g_scan_mutex);
    g_scan_stopped_ready.wait_for(lock, kScanStopTimeout, [token] { return g_scan_stopped || g_scan_token != token; });
    __android_log_print(ANDROID_LOG_DEBUG, "OmniBleNativeBridge",
                        "AndroidBridgeStopScan complete token=%ld resultCount=%zu", token,
                        g_scan_results.size());
    if (g_scan_token == token) {
        g_scan_active = false;
        g_scan_stopped = true;
    }
}

std::vector<DeviceInfo> AndroidBridgeScanResults() {
    std::lock_guard<std::mutex> lock(g_scan_mutex);
    return g_scan_results;
}

bool AndroidBridgeConnect(const std::string& address, const OperationContext& context) {
    context.Check();
    // Match the vendor backend's single retry: the first attempt can fail while
    // the Android stack still holds a stale GATT object for the address. The
    // Java side replaces the session (and closes the old BluetoothGatt) on every
    // connect call, so a second attempt with a fresh object is what recovers.
    const int kMaxAttempts = 2;
    bool connected = false;
    for (int attempt = 0; attempt < kMaxAttempts && !connected; ++attempt) {
        if (attempt > 0) std::this_thread::sleep_for(kConnectRetryDelay);
        context.Check();

        JNIEnv* detach = nullptr;
        JNIEnv* env = Attach(&detach);
        if (env == nullptr || g_bridge == nullptr || g_refs.connect == nullptr) {
            Detach(detach);
            throw BleError(ErrorCode::BluetoothUnavailable, "Android BLE bridge is not initialized.");
        }
        long token = 0;
        std::shared_ptr<PendingCall> pending = RegisterPendingForAddress(&token, address);
        jstring java_address = NewJavaString(env, address);
        const bool string_failed = java_address == nullptr;
        const jint java_code = string_failed
                                   ? -1
                                   : env->CallIntMethod(g_bridge, g_refs.connect, static_cast<jlong>(token),
                                                        java_address, JNI_FALSE);
        const bool java_exception = string_failed || ClearPendingJniException(env);
        if (java_address != nullptr) env->DeleteLocalRef(java_address);
        const int code = java_exception ? -1 : java_code;
        if (code != 0) {
            ReleasePending(token);
            Detach(detach);
            continue;
        }
        int reply_code = -1;
        const bool waited =
            WaitForPending(pending, context.BoundedWaitMs(std::chrono::milliseconds(10000)), &reply_code, nullptr, nullptr);
        ReleasePending(token);
        if (waited && reply_code == 0) {
            // A successful connect may not land the high-priority link on its
            // own; the vendor backend requests it explicitly and treats a
            // refusal as non-fatal. Request it here as well so both backends
            // run the same interval. The call can only fail closed if the
            // method is missing, which is not fatal to the connection.
            if (g_refs.request_priority != nullptr) {
                jstring priority_address = NewJavaString(env, address);
                if (priority_address != nullptr) {
                    env->CallIntMethod(g_bridge, g_refs.request_priority, priority_address,
                                       static_cast<jint>(kConnectionPriorityHigh));
                    ClearPendingJniException(env);
                    env->DeleteLocalRef(priority_address);
                }
            }
            connected = true;
        }
        Detach(detach);
    }
    if (!connected) {
        std::lock_guard<std::mutex> lock(g_connection_mutex);
        g_connection_state[address] = false;
    }
    return connected;
}

void AndroidBridgeDisconnect(const std::string& address) {
    {
        std::lock_guard<std::mutex> lock(g_connection_mutex);
        g_connection_state[address] = false;
    }
    JNIEnv* detach = nullptr;
    JNIEnv* env = Attach(&detach);
    if (env != nullptr && g_bridge != nullptr && g_refs.disconnect != nullptr) {
        jstring java_address = NewJavaString(env, address);
        if (java_address != nullptr) {
            env->CallVoidMethod(g_bridge, g_refs.disconnect, java_address);
            ClearPendingJniException(env);
            env->DeleteLocalRef(java_address);
        }
    }
    Detach(detach);
    // A local disconnect may not produce a Java callback (the GATT object is
    // closed immediately), so pending calls and subscriptions are failed here
    // as well rather than waiting for an event that will never arrive.
    FailPendingForAddress(address);
}

bool AndroidBridgeIsConnected(const std::string& address) {
    std::lock_guard<std::mutex> lock(g_connection_mutex);
    const std::map<std::string, bool>::const_iterator found = g_connection_state.find(address);
    return found != g_connection_state.end() && found->second;
}

std::uint16_t AndroidBridgeRequestMtu(const std::string& address, std::uint16_t requested,
                                      const OperationContext& context) {
    context.Check();
    JNIEnv* detach = nullptr;
    JNIEnv* env = Attach(&detach);
    if (env == nullptr || g_bridge == nullptr || g_refs.request_mtu == nullptr) {
        Detach(detach);
        throw BleError(ErrorCode::NotConnected, "Android BLE bridge is not initialized.");
    }
    long token = 0;
    std::shared_ptr<PendingCall> pending = RegisterPendingForAddress(&token, address);
    jstring java_address = NewJavaString(env, address);
    const bool string_failed = java_address == nullptr;
    const jint java_code = string_failed
                               ? -1
                               : env->CallIntMethod(g_bridge, g_refs.request_mtu, static_cast<jlong>(token),
                                                    java_address, static_cast<jint>(requested));
    const int code = (string_failed || ClearPendingJniException(env)) ? -1 : java_code;
    if (java_address != nullptr) env->DeleteLocalRef(java_address);
    int reply_code = -1;
    std::string payload;
    // A peer that ignores the exchange must not hold the caller for anything
    // like the full operation budget: the reply is a single round trip, so a few
    // seconds separates "slow controller" from "this peer will never answer".
    const int wait_ms = std::min(context.BoundedWaitMs(std::chrono::milliseconds(10000)),
                                 static_cast<int>(kMtuTimeout.count()));
    const bool waited = code == 0 && WaitForPending(pending, wait_ms, &reply_code, &payload, nullptr);
    ReleasePending(token);
    Detach(detach);
    // The Java side reports a transport-level failure through its return code,
    // which fails before anything is queued; a timeout leaves the link usable at
    // its previous MTU, so both degrade to "no negotiation happened".
    if (code != 0) {
        SetError("Android MTU negotiation could not be started.");
        return 0;
    }
    if (!waited || reply_code != 0) {
        SetError("Android MTU negotiation did not complete.");
        return 0;
    }
    const long negotiated = std::strtol(payload.c_str(), nullptr, 10);
    if (negotiated <= 23 || negotiated > 517) {
        SetError("Android MTU negotiation returned an unusable value.");
        return 0;
    }
    return static_cast<std::uint16_t>(negotiated);
}

std::vector<ServiceInfo> AndroidBridgeServices(const std::string& address, const OperationContext& context) {
    context.Check();
    JNIEnv* detach = nullptr;
    JNIEnv* env = Attach(&detach);
    if (env == nullptr || g_bridge == nullptr || g_refs.discover_services == nullptr) {
        Detach(detach);
        throw BleError(ErrorCode::NotConnected, "Android BLE bridge is not initialized.");
    }
    long token = 0;
    std::shared_ptr<PendingCall> pending = RegisterPendingForAddress(&token, address);
    jstring java_address = NewJavaString(env, address);
    const bool string_failed = java_address == nullptr;
    if (!string_failed) {
        env->CallVoidMethod(g_bridge, g_refs.discover_services, static_cast<jlong>(token), java_address);
    }
    const bool java_exception = string_failed || ClearPendingJniException(env);
    if (java_address != nullptr) env->DeleteLocalRef(java_address);
    Detach(detach);
    if (java_exception) {
        ReleasePending(token);
        throw BleError(ErrorCode::OperationFailed, "Android GATT service discovery could not start.");
    }
    int code = -1;
    std::string payload;
    if (!WaitForPending(pending, context.BoundedWaitMs(std::chrono::milliseconds(10000)), &code, &payload, nullptr)) {
        ReleasePending(token);
        throw BleError(ErrorCode::Timeout, "Timed out discovering Android GATT services.");
    }
    ReleasePending(token);
    if (code != 0) throw BleError(android_support::MapGattStatus(code), "Android GATT service discovery failed.");
    std::vector<ServiceInfo> services;
    if (!android_support::DecodeServicesPayload(payload, &services)) {
        throw BleError(ErrorCode::OperationFailed, "Invalid Android service payload.");
    }
    return services;
}

std::vector<std::uint8_t> AndroidBridgeRead(const std::string& address, const std::string& service,
                                            const std::string& characteristic, const OperationContext& context) {
    context.Check();
    JNIEnv* detach = nullptr;
    JNIEnv* env = Attach(&detach);
    if (env == nullptr || g_bridge == nullptr || g_refs.read == nullptr) {
        Detach(detach);
        throw BleError(ErrorCode::NotConnected, "Android BLE bridge is not initialized.");
    }
    long token = 0;
    std::shared_ptr<PendingCall> pending = RegisterPendingForAddress(&token, address);
    LocalRefs refs(env);
    refs.Add(NewJavaString(env, address));
    refs.Add(MakeUuid(env, service));
    refs.Add(MakeUuid(env, characteristic));
    if (!refs.Complete()) {
        refs.Release();
        ReleasePending(token);
        Detach(detach);
        throw BleError(ErrorCode::InvalidArgument,
                       "Android GATT read needs a valid service and characteristic UUID.");
    }
    const jint java_code = env->CallIntMethod(g_bridge, g_refs.read, static_cast<jlong>(token), refs.At(0), refs.At(1),
                                              refs.At(2));
    const int code = ClearPendingJniException(env) ? -1 : java_code;
    refs.Release();
    Detach(detach);
    if (code != 0) {
        ReleasePending(token);
        throw BleError(ErrorCode::NotConnected, "Android GATT read could not start.");
    }
    int reply_code = -1;
    std::vector<std::uint8_t> value;
    if (!WaitForPending(pending, context.BoundedWaitMs(std::chrono::milliseconds(10000)), &reply_code, nullptr, &value) ||
        reply_code != 0) {
        ReleasePending(token);
        throw BleError(ErrorCode::OperationFailed, "Android GATT read failed.");
    }
    ReleasePending(token);
    return value;
}

void AndroidBridgeWrite(const std::string& address, const std::string& service, const std::string& characteristic,
                        const std::vector<std::uint8_t>& data, bool with_response, const OperationContext& context) {
    context.Check();
    JNIEnv* detach = nullptr;
    JNIEnv* env = Attach(&detach);
    if (env == nullptr || g_bridge == nullptr || g_refs.write == nullptr) {
        Detach(detach);
        throw BleError(ErrorCode::NotConnected, "Android BLE bridge is not initialized.");
    }
    long token = 0;
    std::shared_ptr<PendingCall> pending = RegisterPendingForAddress(&token, address);
    LocalRefs refs(env);
    refs.Add(NewJavaString(env, address));
    refs.Add(MakeUuid(env, service));
    refs.Add(MakeUuid(env, characteristic));
    jbyteArray java_data = env->NewByteArray(static_cast<jsize>(data.size()));
    const bool allocation_failed = ClearPendingJniException(env);
    if (!allocation_failed && java_data != nullptr && data.size() > 0) {
        env->SetByteArrayRegion(java_data, 0, static_cast<jsize>(data.size()),
                                reinterpret_cast<const jbyte*>(data.data()));
    }
    const bool copy_failed = ClearPendingJniException(env);
    if (!refs.Complete()) {
        if (java_data != nullptr) env->DeleteLocalRef(java_data);
        refs.Release();
        ReleasePending(token);
        Detach(detach);
        throw BleError(ErrorCode::InvalidArgument,
                       "Android GATT write needs a valid service and characteristic UUID.");
    }
    if (allocation_failed || copy_failed || java_data == nullptr) {
        if (java_data != nullptr) env->DeleteLocalRef(java_data);
        refs.Release();
        ReleasePending(token);
        Detach(detach);
        throw BleError(ErrorCode::OperationFailed, "Android GATT write could not allocate its payload.");
    }
    const jint java_code = env->CallIntMethod(g_bridge, g_refs.write, static_cast<jlong>(token), refs.At(0), refs.At(1),
                                              refs.At(2), java_data, with_response ? JNI_TRUE : JNI_FALSE);
    const int code = ClearPendingJniException(env) ? -1 : java_code;
    env->DeleteLocalRef(java_data);
    refs.Release();
    Detach(detach);
    if (code != 0) {
        ReleasePending(token);
        throw BleError(ErrorCode::OperationFailed, "Android GATT write could not start.");
    }
    // A write without response has no completion callback on Android.
    if (!with_response) {
        ReleasePending(token);
        return;
    }
    int reply_code = -1;
    if (!WaitForPending(pending, context.BoundedWaitMs(std::chrono::milliseconds(10000)), &reply_code, nullptr, nullptr) ||
        reply_code != 0) {
        ReleasePending(token);
        throw BleError(ErrorCode::OperationFailed, "Android GATT write failed.");
    }
    ReleasePending(token);
}

void AndroidBridgeSubscribe(const std::string& address, const std::string& service,
                            const std::string& characteristic, bool indicate, ValueCallback callback,
                            const OperationContext& context) {
    context.Check();
    if (!callback) throw BleError(ErrorCode::InvalidArgument, "Notification callback is empty.");
    JNIEnv* detach = nullptr;
    JNIEnv* env = Attach(&detach);
    if (env == nullptr || g_bridge == nullptr || g_refs.subscribe == nullptr) {
        Detach(detach);
        throw BleError(ErrorCode::NotConnected, "Android BLE bridge is not initialized.");
    }
    // Record the subscription before enabling it: a notification that arrives
    // immediately after the CCCD write must still find its callback.
    {
        std::lock_guard<std::mutex> lock(g_notify_mutex);
        g_notify_callbacks[NotificationKey(address, service, characteristic)] = callback;
    }
    LocalRefs refs(env);
    refs.Add(NewJavaString(env, address));
    refs.Add(MakeUuid(env, service));
    refs.Add(MakeUuid(env, characteristic));
    if (!refs.Complete()) {
        refs.Release();
        Detach(detach);
        std::lock_guard<std::mutex> lock(g_notify_mutex);
        g_notify_callbacks.erase(NotificationKey(address, service, characteristic));
        throw BleError(ErrorCode::InvalidArgument,
                       "Android GATT subscription needs a valid service and characteristic UUID.");
    }
    const jint java_code = env->CallIntMethod(g_bridge, g_refs.subscribe, static_cast<jlong>(0), refs.At(0), refs.At(1),
                                              refs.At(2), indicate ? JNI_TRUE : JNI_FALSE);
    const int code = ClearPendingJniException(env) ? -1 : java_code;
    refs.Release();
    Detach(detach);
    if (code != 0) {
        std::lock_guard<std::mutex> lock(g_notify_mutex);
        g_notify_callbacks.erase(NotificationKey(address, service, characteristic));
        throw BleError(ErrorCode::OperationFailed, "Android GATT subscription failed.");
    }
}

void AndroidBridgeUnsubscribe(const std::string& address, const std::string& service,
                              const std::string& characteristic) {
    JNIEnv* detach = nullptr;
    JNIEnv* env = Attach(&detach);
    if (env != nullptr && g_bridge != nullptr && g_refs.unsubscribe != nullptr) {
        LocalRefs refs(env);
        refs.Add(NewJavaString(env, address));
        refs.Add(MakeUuid(env, service));
        refs.Add(MakeUuid(env, characteristic));
        // A malformed UUID means nothing was ever registered under it, so there
        // is no bridge call to make; the callback map entry is dropped below.
        if (refs.Complete()) {
            env->CallVoidMethod(g_bridge, g_refs.unsubscribe, refs.At(0), refs.At(1), refs.At(2));
            ClearPendingJniException(env);
        }
        refs.Release();
    }
    Detach(detach);
    std::lock_guard<std::mutex> lock(g_notify_mutex);
    g_notify_callbacks.erase(NotificationKey(address, service, characteristic));
}

void AndroidBridgeNotify(const std::string& address, const std::string& service,
                        const std::string& characteristic, const std::vector<std::uint8_t>& data) {
    ValueCallback callback;
    {
        std::lock_guard<std::mutex> lock(g_notify_mutex);
        const std::map<std::string, ValueCallback>::iterator found =
            g_notify_callbacks.find(NotificationKey(address, service, characteristic));
        if (found != g_notify_callbacks.end()) callback = found->second;
    }
    if (callback) callback(data);
}

} }  // namespace omnible::ble

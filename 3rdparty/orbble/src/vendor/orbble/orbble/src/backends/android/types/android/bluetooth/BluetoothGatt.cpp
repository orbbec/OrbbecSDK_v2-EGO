#include "BluetoothGatt.h"
#include <android/log.h>
#include <fmt/core.h>

#include "types/java/util/List.h"

namespace OrbBle {
namespace Android {

namespace {

constexpr int kCompatStatusSuccess = 0;
constexpr int kCompatStatusFailure = -1;
constexpr int kAndroidApiTiramisu = 33;

jint GetAndroidSdkInt(JNIEnv* env) {
    jclass version_class = env->FindClass("android/os/Build$VERSION");
    if (version_class == nullptr) {
        OrbJNI::Object<OrbJNI::LocalRef, jobject>::check_exception(env);
        return 0;
    }

    jfieldID sdk_int_field = env->GetStaticFieldID(version_class, "SDK_INT", "I");
    if (sdk_int_field == nullptr) {
        env->DeleteLocalRef(version_class);
        OrbJNI::Object<OrbJNI::LocalRef, jobject>::check_exception(env);
        return 0;
    }

    const jint sdk_int = env->GetStaticIntField(version_class, sdk_int_field);
    env->DeleteLocalRef(version_class);
    OrbJNI::Object<OrbJNI::LocalRef, jobject>::check_exception(env);
    return sdk_int;
}

jmethodID ResolveCompatMethod(JNIEnv* env, jclass target_class, const char* name, const char* signature) {
    jmethodID method = env->GetMethodID(target_class, name, signature);
    if (method == nullptr && env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    return method;
}

jbyteArray ToJavaByteArray(JNIEnv* env, const std::vector<uint8_t>& value) {
    jbyteArray payload = env->NewByteArray(static_cast<jsize>(value.size()));
    if (payload == nullptr) {
        OrbJNI::Object<OrbJNI::LocalRef, jobject>::check_exception(env);
        throw std::runtime_error("Failed to allocate Java byte array for BluetoothGatt write");
    }

    if (!value.empty()) {
        env->SetByteArrayRegion(
            payload, 0, static_cast<jsize>(value.size()), reinterpret_cast<const jbyte*>(value.data()));
        OrbJNI::Object<OrbJNI::LocalRef, jobject>::check_exception(env);
    }

    return payload;
}

}  // namespace

OrbJNI::GlobalRef<jclass> BluetoothGatt::_cls;
jmethodID BluetoothGatt::_method_close = nullptr;
jmethodID BluetoothGatt::_method_connect = nullptr;
jmethodID BluetoothGatt::_method_disconnect = nullptr;
jmethodID BluetoothGatt::_method_discoverServices = nullptr;
jmethodID BluetoothGatt::_method_getServices = nullptr;
jmethodID BluetoothGatt::_method_readCharacteristic = nullptr;
jmethodID BluetoothGatt::_method_readDescriptor = nullptr;
jmethodID BluetoothGatt::_method_setCharacteristicNotification = nullptr;
jmethodID BluetoothGatt::_method_writeCharacteristic = nullptr;
jmethodID BluetoothGatt::_method_writeDescriptor = nullptr;
jmethodID BluetoothGatt::_method_requestConnectionPriority = nullptr;
jmethodID BluetoothGatt::_method_requestMtu = nullptr;
// Define the JNI descriptor
const OrbJNI::JNIDescriptor BluetoothGatt::descriptor{
    "android/bluetooth/BluetoothGatt", // Java class name
    &_cls,                             // Where to store the jclass
    {                                  // Methods to preload
        {"close", "()V", &_method_close},
        {"connect", "()Z", &_method_connect},
        {"disconnect", "()V", &_method_disconnect},
        {"discoverServices", "()Z", &_method_discoverServices},
        {"getServices", "()Ljava/util/List;", &_method_getServices},
        {"readCharacteristic", "(Landroid/bluetooth/BluetoothGattCharacteristic;)Z", &_method_readCharacteristic},
        {"readDescriptor", "(Landroid/bluetooth/BluetoothGattDescriptor;)Z", &_method_readDescriptor},
        {"setCharacteristicNotification", "(Landroid/bluetooth/BluetoothGattCharacteristic;Z)Z", &_method_setCharacteristicNotification},
        {"writeCharacteristic", "(Landroid/bluetooth/BluetoothGattCharacteristic;)Z", &_method_writeCharacteristic},
        {"writeDescriptor", "(Landroid/bluetooth/BluetoothGattDescriptor;)Z", &_method_writeDescriptor},
        {"requestConnectionPriority", "(I)Z", &_method_requestConnectionPriority},
        {"requestMtu", "(I)Z", &_method_requestMtu}
    }};

const OrbJNI::AutoRegister<BluetoothGatt> BluetoothGatt::registrar{&descriptor};

BluetoothGatt::BluetoothGatt() {}

BluetoothGatt::BluetoothGatt(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj) : _obj(obj) {}

void BluetoothGatt::close() {
    if (!_obj) throw std::runtime_error("BluetoothGatt is not initialized");
    _obj.call_void_method(_method_close);
}

bool BluetoothGatt::connect() {
    if (!_obj) throw std::runtime_error("BluetoothGatt is not initialized");
    return _obj.call_boolean_method(_method_connect);
}

void BluetoothGatt::disconnect() {
    if (!_obj) throw std::runtime_error("BluetoothGatt is not initialized");
    _obj.call_void_method(_method_disconnect);
}

bool BluetoothGatt::discoverServices() {
    if (!_obj) throw std::runtime_error("BluetoothGatt is not initialized");
    return _obj.call_boolean_method(_method_discoverServices);
}

std::vector<BluetoothGattService> BluetoothGatt::getServices() {
    if (!_obj) throw std::runtime_error("BluetoothGatt is not initialized");
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> services_obj = _obj.call_object_method(_method_getServices);
    if (!services_obj) return std::vector<BluetoothGattService>();

    std::vector<BluetoothGattService> result;
    // Assuming JNI::Types::List and related classes are adapted to OrbJNI namespace
    // This part might need further adjustment based on how List and Iterator are implemented in OrbJNI
    List list(services_obj.to_global());
    Iterator iterator = list.iterator();
    while (iterator.hasNext()) {
        OrbJNI::Object<OrbJNI::GlobalRef, jobject> service = iterator.next();
        if (!service) continue;
        result.push_back(BluetoothGattService(service));
    }
    return result;
}

bool BluetoothGatt::readCharacteristic(BluetoothGattCharacteristic characteristic) {
    if (!_obj) throw std::runtime_error("BluetoothGatt is not initialized");
    return _obj.call_boolean_method(_method_readCharacteristic, characteristic.getObject().get());
}

bool BluetoothGatt::readDescriptor(BluetoothGattDescriptor descriptor) {
    if (!_obj) throw std::runtime_error("BluetoothGatt is not initialized");
    return _obj.call_boolean_method(_method_readDescriptor, descriptor.getObject().get());
}

bool BluetoothGatt::setCharacteristicNotification(BluetoothGattCharacteristic characteristic, bool enable) {
    if (!_obj) throw std::runtime_error("BluetoothGatt is not initialized");
    return _obj.call_boolean_method(_method_setCharacteristicNotification, characteristic.getObject().get(), enable);
}

bool BluetoothGatt::writeCharacteristic(BluetoothGattCharacteristic characteristic) {
    if (!_obj) throw std::runtime_error("BluetoothGatt is not initialized");
    return _obj.call_boolean_method(_method_writeCharacteristic, characteristic.getObject().get());
}

int BluetoothGatt::writeCharacteristic(
    BluetoothGattCharacteristic characteristic, const std::vector<uint8_t>& value, int writeType) {
    if (!_obj) throw std::runtime_error("BluetoothGatt is not initialized");

    JNIEnv* env = OrbJNI::VM::env();
    if (GetAndroidSdkInt(env) >= kAndroidApiTiramisu) {
        jmethodID compat_method = ResolveCompatMethod(
            env,
            _cls.get(),
            "writeCharacteristic",
            "(Landroid/bluetooth/BluetoothGattCharacteristic;[BI)I");
        if (compat_method != nullptr) {
            jbyteArray payload = ToJavaByteArray(env, value);
            const jint status = env->CallIntMethod(
                _obj.get(), compat_method, characteristic.getObject().get(), payload, static_cast<jint>(writeType));
            env->DeleteLocalRef(payload);
            OrbJNI::Object<OrbJNI::LocalRef, jobject>::check_exception(env);
            return static_cast<int>(status);
        }
    }

    characteristic.setWriteType(writeType);
    if (!characteristic.setValue(value)) {
        return kCompatStatusFailure;
    }
    return _obj.call_boolean_method(_method_writeCharacteristic, characteristic.getObject().get())
        ? kCompatStatusSuccess
        : kCompatStatusFailure;
}

bool BluetoothGatt::writeDescriptor(BluetoothGattDescriptor descriptor) {
    if (!_obj) throw std::runtime_error("BluetoothGatt is not initialized");
    return _obj.call_boolean_method(_method_writeDescriptor, descriptor.getObject().get());
}

int BluetoothGatt::writeDescriptor(BluetoothGattDescriptor descriptor, const std::vector<uint8_t>& value) {
    if (!_obj) throw std::runtime_error("BluetoothGatt is not initialized");

    JNIEnv* env = OrbJNI::VM::env();
    if (GetAndroidSdkInt(env) >= kAndroidApiTiramisu) {
        jmethodID compat_method = ResolveCompatMethod(
            env, _cls.get(), "writeDescriptor", "(Landroid/bluetooth/BluetoothGattDescriptor;[B)I");
        if (compat_method != nullptr) {
            jbyteArray payload = ToJavaByteArray(env, value);
            const jint status =
                env->CallIntMethod(_obj.get(), compat_method, descriptor.getObject().get(), payload);
            env->DeleteLocalRef(payload);
            OrbJNI::Object<OrbJNI::LocalRef, jobject>::check_exception(env);
            return static_cast<int>(status);
        }
    }

    if (!descriptor.setValue(value)) {
        return kCompatStatusFailure;
    }
    return _obj.call_boolean_method(_method_writeDescriptor, descriptor.getObject().get())
        ? kCompatStatusSuccess
        : kCompatStatusFailure;
}

bool BluetoothGatt::requestConnectionPriority(int connectionPriority) {
    if (!_obj) throw std::runtime_error("BluetoothGatt is not initialized");
    return _obj.call_boolean_method(_method_requestConnectionPriority, connectionPriority);
}

bool BluetoothGatt::requestMtu(int mtu) {
    if (!_obj) throw std::runtime_error("BluetoothGatt is not initialized");
    return _obj.call_boolean_method(_method_requestMtu, mtu);
}

}  // namespace Android
}  // namespace OrbBle

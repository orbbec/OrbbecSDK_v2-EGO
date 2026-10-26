#include "BluetoothGattCallback.h"
#include <CommonUtils.h>

#include "../types/android/bluetooth/BluetoothGattCharacteristic.h"

#include <orbble/Exceptions.h>
#include <orbjni/Common.hpp>
#include <climits>
#include "LoggingInternal.h"

namespace OrbBle {
namespace Android {
namespace Bridge {

namespace {

constexpr uint16_t kDefaultGattMtu = 23;

std::string CharacteristicKey(OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic) {
    if (!characteristic) {
        return {};
    }

    BluetoothGattCharacteristic characteristic_wrapper(characteristic);
    return fmt::format("{}#{}", characteristic_wrapper.getUuid(), characteristic_wrapper.getInstanceId());
}

}  // namespace

OrbJNI::GlobalRef<jclass> BluetoothGattCallback::_cls;
jmethodID BluetoothGattCallback::_constructor = nullptr;
kvn::safe_map<OrbJNI::Object<OrbJNI::GlobalRef, jobject>, BluetoothGattCallback*, OrbJNI::ObjectComparator<OrbJNI::GlobalRef, jobject>> BluetoothGattCallback::_map;

// Define the JNI descriptor
const OrbJNI::JNIDescriptor BluetoothGattCallback::descriptor{
    "com/orb/orbble/bridge/BluetoothGattCallback", // Java class name
    &_cls,                                                // Where to store the jclass
    {                                                     // Methods to preload
     {"<init>", "()V", &_constructor}                     // Constructor
    }};

const OrbJNI::AutoRegister<BluetoothGattCallback> BluetoothGattCallback::registrar{&descriptor};

#define GET_CALLBACK_OBJECT_OR_RETURN(thiz)                                                                \
    ({                                                                                                     \
        auto callback_opt = BluetoothGattCallback::_map.get(thiz);                                         \
        if (!callback_opt) {                                                                               \
            ORBBLE_LOG_FATAL("Failed to find BluetoothGattCallback object. This should never happen."); \
            return;                                                                                        \
        }                                                                                                  \
        callback_opt.value();                                                                              \
    })

BluetoothGattCallback::BluetoothGattCallback() : connected(false), services_discovered(false), mtu(kDefaultGattMtu) {
    if (!_cls.get()) {
        throw std::runtime_error("BluetoothGattCallback JNI resources not preloaded. Ensure OrbJNI::Registrar::preload() is called.");
    }

    OrbJNI::Env env;
    jobject local_obj = env->NewObject(_cls.get(), _constructor);
    if (local_obj == nullptr) {
        throw std::runtime_error("Failed to create BluetoothGattCallback Java instance");
    }

    _obj = OrbJNI::Object<OrbJNI::GlobalRef, jobject>(local_obj);
    env->DeleteLocalRef(local_obj);

    _map.insert(_obj, this);
}

BluetoothGattCallback::~BluetoothGattCallback() { _map.erase(_obj); }

void BluetoothGattCallback::set_callback_onConnectionStateChange(std::function<void(int, int)> callback) {
    if (callback) {
        _callback_onConnectionStateChange.load(callback);
    } else {
        _callback_onConnectionStateChange.unload();
    }
}

void BluetoothGattCallback::set_callback_onServicesDiscovered(std::function<void(int)> callback) {
    if (callback) {
        _callback_onServicesDiscovered.load(callback);
    } else {
        _callback_onServicesDiscovered.unload();
    }
}

void BluetoothGattCallback::set_callback_onCharacteristicChanged(OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic,
                                                                 std::function<void(std::vector<uint8_t>)> callback) {
    const std::string characteristic_key = CharacteristicKey(characteristic);
    if (callback) {
        _callback_onCharacteristicChanged[characteristic_key].load(callback);
    } else {
        _callback_onCharacteristicChanged[characteristic_key].unload();
    }
}

void BluetoothGattCallback::clear_callback_onCharacteristicChanged(OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic) {
    _callback_onCharacteristicChanged[CharacteristicKey(characteristic)].unload();
}

void BluetoothGattCallback::set_flag_characteristicWritePending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic) {
    auto& flag_data = _flag_characteristicWritePending[CharacteristicKey(characteristic)];

    std::lock_guard<std::mutex> lock(flag_data.mtx);
    flag_data.flag = true;
    flag_data.status = 0;
}

void BluetoothGattCallback::clear_flag_characteristicWritePending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic, int status) {
    auto& flag_data = _flag_characteristicWritePending[CharacteristicKey(characteristic)];
    {
        std::lock_guard<std::mutex> lock(flag_data.mtx);
        flag_data.flag = false;
        flag_data.status = status;
    }
    flag_data.cv.notify_all();
}

void BluetoothGattCallback::wait_flag_characteristicWritePending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic) {
    const std::string characteristic_key = CharacteristicKey(characteristic);
    auto& flag_data = _flag_characteristicWritePending[characteristic_key];
    std::unique_lock<std::mutex> lock(flag_data.mtx);
    flag_data.cv.wait_for(lock, std::chrono::seconds(5), [&flag_data] { return !flag_data.flag; });

    if (flag_data.flag) {
        // Timeout has occurred.
        throw std::runtime_error("Timed out waiting for characteristic write callback for " + characteristic_key);
    }

    if (flag_data.status != 0) {
        throw Exception::OperationFailed(fmt::format("Characteristic write failed with GATT status {}", flag_data.status));
    }
}

void BluetoothGattCallback::set_flag_characteristicReadPending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic) {
    auto& flag_data = _flag_characteristicReadPending[CharacteristicKey(characteristic)];

    std::lock_guard<std::mutex> lock(flag_data.mtx);
    flag_data.flag = true;
    flag_data.status = 0;
}

void BluetoothGattCallback::clear_flag_characteristicReadPending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic,
                                                                 std::vector<uint8_t> value, int status) {
    auto& flag_data = _flag_characteristicReadPending[CharacteristicKey(characteristic)];
    {
        std::lock_guard<std::mutex> lock(flag_data.mtx);
        flag_data.flag = false;
        flag_data.value = value;
        flag_data.status = status;
    }
    flag_data.cv.notify_all();
}

std::vector<uint8_t> BluetoothGattCallback::wait_flag_characteristicReadPending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic) {
    const std::string characteristic_key = CharacteristicKey(characteristic);
    auto& flag_data = _flag_characteristicReadPending[characteristic_key];
    std::unique_lock<std::mutex> lock(flag_data.mtx);
    flag_data.cv.wait_for(lock, std::chrono::seconds(5), [&flag_data] { return !flag_data.flag; });

    if (flag_data.flag) {
        // Timeout has occurred.
        throw std::runtime_error("Timed out waiting for characteristic read callback for " + characteristic_key);
    }

    if (flag_data.status != 0) {
        throw Exception::OperationFailed(fmt::format("Characteristic read failed with GATT status {}", flag_data.status));
    }

    return flag_data.value;
}

void BluetoothGattCallback::set_flag_descriptorWritePending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor) {
    auto& flag_data = _flag_descriptorWritePending[descriptor];

    std::lock_guard<std::mutex> lock(flag_data.mtx);
    flag_data.flag = true;
    flag_data.status = 0;
}

void BluetoothGattCallback::clear_flag_descriptorWritePending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor, int status) {
    auto& flag_data = _flag_descriptorWritePending[descriptor];
    {
        std::lock_guard<std::mutex> lock(flag_data.mtx);
        flag_data.flag = false;
        flag_data.status = status;
    }
    flag_data.cv.notify_all();
}

void BluetoothGattCallback::wait_flag_descriptorWritePending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor) {
    auto& flag_data = _flag_descriptorWritePending[descriptor];
    std::unique_lock<std::mutex> lock(flag_data.mtx);
    flag_data.cv.wait_for(lock, std::chrono::seconds(5), [&flag_data] { return !flag_data.flag; });

    if (flag_data.flag) {
        // Timeout has occurred.
        throw std::runtime_error("Failed to write descriptor");
    }

    if (flag_data.status != 0) {
        throw Exception::OperationFailed(fmt::format("Descriptor write failed with GATT status {}", flag_data.status));
    }
}

void BluetoothGattCallback::set_flag_descriptorReadPending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor) {
    auto& flag_data = _flag_descriptorReadPending[descriptor];

    std::lock_guard<std::mutex> lock(flag_data.mtx);
    flag_data.flag = true;
    flag_data.status = 0;
}

void BluetoothGattCallback::clear_flag_descriptorReadPending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor, std::vector<uint8_t> value, int status) {
    auto& flag_data = _flag_descriptorReadPending[descriptor];
    {
        std::lock_guard<std::mutex> lock(flag_data.mtx);
        flag_data.flag = false;
        flag_data.value = value;
        flag_data.status = status;
    }
    flag_data.cv.notify_all();
}

std::vector<uint8_t> BluetoothGattCallback::wait_flag_descriptorReadPending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor) {
    auto& flag_data = _flag_descriptorReadPending[descriptor];
    std::unique_lock<std::mutex> lock(flag_data.mtx);
    flag_data.cv.wait_for(lock, std::chrono::seconds(5), [&flag_data] { return !flag_data.flag; });

    if (flag_data.flag) {
        // Timeout has occurred.
        throw std::runtime_error("Failed to read descriptor");
    }

    if (flag_data.status != 0) {
        throw Exception::OperationFailed(fmt::format("Descriptor read failed with GATT status {}", flag_data.status));
    }

    return flag_data.value;
}

void BluetoothGattCallback::set_flag_mtuChangePending() {
    std::lock_guard<std::mutex> lock(_flag_mtuChangePending.mtx);
    _flag_mtuChangePending.flag = true;
    _flag_mtuChangePending.status = 0;
}

void BluetoothGattCallback::clear_flag_mtuChangePending(int new_mtu, int status) {
    {
        std::lock_guard<std::mutex> lock(_flag_mtuChangePending.mtx);
        _flag_mtuChangePending.flag = false;
        _flag_mtuChangePending.status = status;
        if (status == 0 && new_mtu > 0) {
            mtu = static_cast<uint16_t>(new_mtu);
        }
    }
    _flag_mtuChangePending.cv.notify_all();
}

void BluetoothGattCallback::wait_flag_mtuChangePending() {
    std::unique_lock<std::mutex> lock(_flag_mtuChangePending.mtx);
    _flag_mtuChangePending.cv.wait_for(lock, std::chrono::seconds(5),
                                       [this] { return !_flag_mtuChangePending.flag; });

    if (_flag_mtuChangePending.flag) {
        throw std::runtime_error("Timed out waiting for MTU change callback");
    }

    if (_flag_mtuChangePending.status != 0) {
        throw Exception::OperationFailed(fmt::format("MTU change failed with GATT status {}", _flag_mtuChangePending.status));
    }
}

// JNI Callbacks

void BluetoothGattCallback::jni_onConnectionStateChangeCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, jint status, jint new_state) {
    auto msg = fmt::format("onConnectionStateChangeCallback status: {} new_state: {}", status, new_state);
    ORBBLE_LOG_INFO(msg);

    BluetoothGattCallback* obj = GET_CALLBACK_OBJECT_OR_RETURN(thiz_obj);
    const bool connected = status == 0 && new_state == 2;
    obj->connected = connected;
    if (!connected) {
        // Services need to be rediscovered on the next connection.
        obj->services_discovered = false;
        obj->mtu = kDefaultGattMtu;
    }
    SAFE_CALLBACK_CALL(obj->_callback_onConnectionStateChange, status, new_state);
}

void BluetoothGattCallback::jni_onServicesDiscoveredCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, jint status) {
    auto msg = fmt::format("onServicesDiscoveredCallback status: {}", status);
    ORBBLE_LOG_INFO(msg);

    BluetoothGattCallback* obj = GET_CALLBACK_OBJECT_OR_RETURN(thiz_obj);
    if (status != 0) {
        obj->services_discovered = false;
        ORBBLE_LOG_ERROR(fmt::format("Service discovery failed with GATT status {}", status));
    } else {
        obj->services_discovered = true;
    }
    SAFE_CALLBACK_CALL(obj->_callback_onServicesDiscovered, status);
}

void BluetoothGattCallback::jni_onServiceChangedCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj) {
    // NOTE: If this one gets triggered we're kinda screwed.
    auto msg = "onServiceChangedCallback";
    ORBBLE_LOG_INFO(msg);

    BluetoothGattCallback* obj = GET_CALLBACK_OBJECT_OR_RETURN(thiz_obj);
}

void BluetoothGattCallback::jni_onCharacteristicChangedCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic_obj,
                                                                OrbJNI::ByteArray<OrbJNI::GlobalRef> value) {
    auto msg = "onCharacteristicChangedCallback with value: " + value.bytes().toHex(true);
    ORBBLE_LOG_INFO(msg);

    BluetoothGattCallback* obj = GET_CALLBACK_OBJECT_OR_RETURN(thiz_obj);
    auto& callback = obj->_callback_onCharacteristicChanged[CharacteristicKey(characteristic_obj)];
    if (callback) {
        SAFE_CALLBACK_CALL(callback, value.bytes());
    }
}

void BluetoothGattCallback::jni_onCharacteristicReadCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic_obj,
                                                             OrbJNI::ByteArray<OrbJNI::GlobalRef> value, jint status) {
    auto msg = "onCharacteristicReadCallback";
    ORBBLE_LOG_INFO(msg);

    BluetoothGattCallback* obj = GET_CALLBACK_OBJECT_OR_RETURN(thiz_obj);
    obj->clear_flag_characteristicReadPending(characteristic_obj, value.bytes(), status);
}

void BluetoothGattCallback::jni_onCharacteristicWriteCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic_obj,
                                                              jint status) {
    auto msg = "onCharacteristicWriteCallback";
    ORBBLE_LOG_INFO(msg);

    BluetoothGattCallback* obj = GET_CALLBACK_OBJECT_OR_RETURN(thiz_obj);
    obj->clear_flag_characteristicWritePending(characteristic_obj, status);
}

void BluetoothGattCallback::jni_onDescriptorReadCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor_obj,
                                                         OrbJNI::ByteArray<OrbJNI::GlobalRef> value, jint status) {
    auto msg = "onDescriptorReadCallback";
    ORBBLE_LOG_INFO(msg);

    BluetoothGattCallback* obj = GET_CALLBACK_OBJECT_OR_RETURN(thiz_obj);
    obj->clear_flag_descriptorReadPending(descriptor_obj, value.bytes(), status);
}

void BluetoothGattCallback::jni_onDescriptorWriteCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor_obj,
                                                          jint status) {
    auto msg = "onDescriptorWriteCallback";
    ORBBLE_LOG_INFO(msg);

    BluetoothGattCallback* obj = GET_CALLBACK_OBJECT_OR_RETURN(thiz_obj);
    obj->clear_flag_descriptorWritePending(descriptor_obj, status);
}

void BluetoothGattCallback::jni_onMtuChangedCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, jint mtu, jint status) {
    auto msg = fmt::format("onMtuChangedCallback mtu: {} status: {}", mtu, status);
    ORBBLE_LOG_INFO(msg);

    BluetoothGattCallback* obj = GET_CALLBACK_OBJECT_OR_RETURN(thiz_obj);
    if (status != 0) {
        ORBBLE_LOG_ERROR(fmt::format("MTU change failed with GATT status {}", status));
    }
    obj->clear_flag_mtuChangePending(mtu, status);
}

void BluetoothGattCallback::jni_onPhyReadCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, jint tx_phy, jint rx_phy, jint status) {
    auto msg = "onPhyReadCallback";
    ORBBLE_LOG_INFO(msg);

    BluetoothGattCallback* obj = GET_CALLBACK_OBJECT_OR_RETURN(thiz_obj);
}

void BluetoothGattCallback::jni_onPhyUpdateCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, jint tx_phy, jint rx_phy, jint status) {
    auto msg = "onPhyUpdateCallback";
    ORBBLE_LOG_INFO(msg);

    BluetoothGattCallback* obj = GET_CALLBACK_OBJECT_OR_RETURN(thiz_obj);
}

void BluetoothGattCallback::jni_onReadRemoteRssiCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, jint rssi, jint status) {
    auto msg = "onReadRemoteRssiCallback";
    ORBBLE_LOG_INFO(msg);

    BluetoothGattCallback* obj = GET_CALLBACK_OBJECT_OR_RETURN(thiz_obj);
}

void BluetoothGattCallback::jni_onReliableWriteCompletedCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, jint status) {
    auto msg = "onReliableWriteCompletedCallback";
    ORBBLE_LOG_INFO(msg);

    BluetoothGattCallback* obj = GET_CALLBACK_OBJECT_OR_RETURN(thiz_obj);
}

}  // namespace Bridge
}  // namespace Android
}  // namespace OrbBle

extern "C" {
// clang-format off

JNIEXPORT void JNICALL Java_com_orb_orbble_bridge_BluetoothGattCallback_onConnectionStateChangeCallback(
    JNIEnv* env, jobject thiz, jobject gatt, jint status, jint new_state) {
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj(thiz);
    OrbJNI::Runner::get().enqueue([thiz_obj, status, new_state]() {
        OrbBle::Android::Bridge::BluetoothGattCallback::jni_onConnectionStateChangeCallback(thiz_obj, status, new_state);
    });
}

JNIEXPORT void JNICALL Java_com_orb_orbble_bridge_BluetoothGattCallback_onServicesDiscoveredCallback(
    JNIEnv* env, jobject thiz, jobject gatt, jint status) {
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj(thiz);
    OrbJNI::Runner::get().enqueue([thiz_obj, status]() {
        OrbBle::Android::Bridge::BluetoothGattCallback::jni_onServicesDiscoveredCallback(thiz_obj, status);
    });
}

JNIEXPORT void JNICALL Java_com_orb_orbble_bridge_BluetoothGattCallback_onServiceChangedCallback(
    JNIEnv* env, jobject thiz, jobject gatt) {
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj(thiz);
    OrbJNI::Runner::get().enqueue([thiz_obj]() {
        OrbBle::Android::Bridge::BluetoothGattCallback::jni_onServiceChangedCallback(thiz_obj);
    });
}

JNIEXPORT void JNICALL Java_com_orb_orbble_bridge_BluetoothGattCallback_onCharacteristicChangedCallback(
    JNIEnv* env, jobject thiz, jobject gatt, jobject characteristic, jbyteArray value) {
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj(thiz);
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic_obj(characteristic);
    OrbJNI::ByteArray<OrbJNI::GlobalRef> value_obj(value);
    OrbJNI::Runner::get().enqueue([thiz_obj, characteristic_obj, value_obj]() {
        OrbBle::Android::Bridge::BluetoothGattCallback::jni_onCharacteristicChangedCallback(thiz_obj, characteristic_obj, value_obj);
    });
}

JNIEXPORT void JNICALL Java_com_orb_orbble_bridge_BluetoothGattCallback_onCharacteristicReadCallback(
    JNIEnv* env, jobject thiz, jobject gatt, jobject characteristic, jbyteArray value, jint status) {
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj(thiz);
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic_obj(characteristic);
    OrbJNI::ByteArray<OrbJNI::GlobalRef> value_obj(value);
    OrbJNI::Runner::get().enqueue([thiz_obj, characteristic_obj, value_obj, status]() {
        OrbBle::Android::Bridge::BluetoothGattCallback::jni_onCharacteristicReadCallback(thiz_obj, characteristic_obj, value_obj, status);
    });
}

JNIEXPORT void JNICALL Java_com_orb_orbble_bridge_BluetoothGattCallback_onCharacteristicWriteCallback(
    JNIEnv* env, jobject thiz, jobject gatt, jobject characteristic, jint status) {
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj(thiz);
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic_obj(characteristic);
    OrbJNI::Runner::get().enqueue([thiz_obj, characteristic_obj, status]() {
        OrbBle::Android::Bridge::BluetoothGattCallback::jni_onCharacteristicWriteCallback(thiz_obj, characteristic_obj, status);
    });
}

JNIEXPORT void JNICALL Java_com_orb_orbble_bridge_BluetoothGattCallback_onDescriptorReadCallback(
    JNIEnv* env, jobject thiz, jobject gatt, jobject descriptor, jbyteArray value, jint status) {
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj(thiz);
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor_obj(descriptor);
    OrbJNI::ByteArray<OrbJNI::GlobalRef> value_obj(value);
    OrbJNI::Runner::get().enqueue([thiz_obj, descriptor_obj, value_obj, status]() {
        OrbBle::Android::Bridge::BluetoothGattCallback::jni_onDescriptorReadCallback(thiz_obj, descriptor_obj, value_obj, status);
    });
}

JNIEXPORT void JNICALL Java_com_orb_orbble_bridge_BluetoothGattCallback_onDescriptorWriteCallback(
    JNIEnv* env, jobject thiz, jobject gatt, jobject descriptor, jint status) {
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj(thiz);
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor_obj(descriptor);
    OrbJNI::Runner::get().enqueue([thiz_obj, descriptor_obj, status]() {
        OrbBle::Android::Bridge::BluetoothGattCallback::jni_onDescriptorWriteCallback(thiz_obj, descriptor_obj, status);
    });
}

JNIEXPORT void JNICALL Java_com_orb_orbble_bridge_BluetoothGattCallback_onMtuChangedCallback(
    JNIEnv* env, jobject thiz, jobject gatt, jint mtu, jint status) {
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj(thiz);
    OrbJNI::Runner::get().enqueue([thiz_obj, mtu, status]() {
        OrbBle::Android::Bridge::BluetoothGattCallback::jni_onMtuChangedCallback(thiz_obj, mtu, status);
    });
}

JNIEXPORT void JNICALL Java_com_orb_orbble_bridge_BluetoothGattCallback_onPhyReadCallback(
    JNIEnv* env, jobject thiz, jobject gatt, jint tx_phy, jint rx_phy, jint status) {
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj(thiz);
    OrbJNI::Runner::get().enqueue([thiz_obj, tx_phy, rx_phy, status]() {
        OrbBle::Android::Bridge::BluetoothGattCallback::jni_onPhyReadCallback(thiz_obj, tx_phy, rx_phy, status);
    });
}

JNIEXPORT void JNICALL Java_com_orb_orbble_bridge_BluetoothGattCallback_onPhyUpdateCallback(
    JNIEnv* env, jobject thiz, jobject gatt, jint tx_phy, jint rx_phy, jint status) {
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj(thiz);
    OrbJNI::Runner::get().enqueue([thiz_obj, tx_phy, rx_phy, status]() {
        OrbBle::Android::Bridge::BluetoothGattCallback::jni_onPhyUpdateCallback(thiz_obj, tx_phy, rx_phy, status);
    });
}

JNIEXPORT void JNICALL Java_com_orb_orbble_bridge_BluetoothGattCallback_onReadRemoteRssiCallback(
    JNIEnv* env, jobject thiz, jobject gatt, jint rssi, jint status) {
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj(thiz);
    OrbJNI::Runner::get().enqueue([thiz_obj, rssi, status]() {
        OrbBle::Android::Bridge::BluetoothGattCallback::jni_onReadRemoteRssiCallback(thiz_obj, rssi, status);
    });
}

JNIEXPORT void JNICALL Java_com_orb_orbble_bridge_BluetoothGattCallback_onReliableWriteCompletedCallback(
    JNIEnv* env, jobject thiz, jobject gatt, jint status) {
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj(thiz);
    OrbJNI::Runner::get().enqueue([thiz_obj, status]() {
        OrbBle::Android::Bridge::BluetoothGattCallback::jni_onReliableWriteCompletedCallback(thiz_obj, status);
    });
}

// clang-format on
}  // extern "C"

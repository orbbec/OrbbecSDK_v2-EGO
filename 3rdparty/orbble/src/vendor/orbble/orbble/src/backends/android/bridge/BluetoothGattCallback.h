#pragma once

#include <atomic>
#include <condition_variable>
#include <kvn_safe_callback.hpp>
#include <kvn_safe_map.hpp>
#include <mutex>
#include <string>
#include "orbjni/Common.hpp"
#include "orbjni/Registry.hpp"

namespace OrbBle {
namespace Android {
namespace Bridge {

class BluetoothGattCallback {
  public:
    BluetoothGattCallback();
    virtual ~BluetoothGattCallback();
    jobject get() const { return _obj.get(); }  // TODO: Remove once nothing uses this

    void set_callback_onConnectionStateChange(std::function<void(int status, int new_state)> callback);
    void set_callback_onServicesDiscovered(std::function<void(int status)> callback);

    void set_callback_onCharacteristicChanged(OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic,
                                              std::function<void(std::vector<uint8_t> value)> callback);
    void clear_callback_onCharacteristicChanged(OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic);

    void set_flag_characteristicWritePending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic);
    void clear_flag_characteristicWritePending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic, int status);
    void wait_flag_characteristicWritePending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic);

    void set_flag_characteristicReadPending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic);
    void clear_flag_characteristicReadPending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic, std::vector<uint8_t> value, int status);
    std::vector<uint8_t> wait_flag_characteristicReadPending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic);

    void set_flag_descriptorWritePending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor);
    void clear_flag_descriptorWritePending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor, int status);
    void wait_flag_descriptorWritePending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor);

    void set_flag_descriptorReadPending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor);
    void clear_flag_descriptorReadPending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor, std::vector<uint8_t> value, int status);
    std::vector<uint8_t> wait_flag_descriptorReadPending(OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor);

    void set_flag_mtuChangePending();
    void clear_flag_mtuChangePending(int mtu, int status);
    void wait_flag_mtuChangePending();

    std::atomic<bool> connected;
    std::atomic<bool> services_discovered;
    std::atomic<uint16_t> mtu;

    // Not for public use
    // clang-format off
    static void jni_onConnectionStateChangeCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, jint status, jint new_state);
    static void jni_onServicesDiscoveredCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, jint status);
    static void jni_onServiceChangedCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj);

    static void jni_onCharacteristicChangedCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic_obj, OrbJNI::ByteArray<OrbJNI::GlobalRef> value);
    static void jni_onCharacteristicReadCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic_obj, OrbJNI::ByteArray<OrbJNI::GlobalRef> value, jint status);
    static void jni_onCharacteristicWriteCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, OrbJNI::Object<OrbJNI::GlobalRef, jobject> characteristic_obj, jint status);

    static void jni_onDescriptorReadCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor_obj, OrbJNI::ByteArray<OrbJNI::GlobalRef> value, jint status);
    static void jni_onDescriptorWriteCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, OrbJNI::Object<OrbJNI::GlobalRef, jobject> descriptor_obj, jint status);

    static void jni_onMtuChangedCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, jint mtu, jint status);
    static void jni_onPhyReadCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, jint txPhy, jint rxPhy, jint status);
    static void jni_onPhyUpdateCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, jint txPhy, jint rxPhy, jint status);
    static void jni_onReadRemoteRssiCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, jint rssi, jint status);
    static void jni_onReliableWriteCompletedCallback(OrbJNI::Object<OrbJNI::GlobalRef, jobject> thiz_obj, jint status);
    // clang-format on

  private:
    struct FlagData {
        bool flag = false;
        int status = 0;  // GATT status of the completed operation (0 == GATT_SUCCESS)
        std::condition_variable cv;
        std::mutex mtx;
        std::vector<uint8_t> value;
    };

    static OrbJNI::GlobalRef<jclass> _cls;
    static jmethodID _constructor;

    static kvn::safe_map<OrbJNI::Object<OrbJNI::GlobalRef, jobject>, BluetoothGattCallback*, OrbJNI::ObjectComparator<OrbJNI::GlobalRef, jobject>> _map;

    OrbJNI::Object<OrbJNI::GlobalRef, jobject> _obj;

    kvn::safe_callback<void(int, int)> _callback_onConnectionStateChange;
    kvn::safe_callback<void(int)> _callback_onServicesDiscovered;

    kvn::safe_map<std::string, kvn::safe_callback<void(std::vector<uint8_t>)>> _callback_onCharacteristicChanged;

    kvn::safe_map<std::string, FlagData> _flag_characteristicWritePending;
    kvn::safe_map<std::string, FlagData> _flag_characteristicReadPending;
    kvn::safe_map<OrbJNI::Object<OrbJNI::GlobalRef, jobject>, FlagData, OrbJNI::ObjectComparator<OrbJNI::GlobalRef, jobject>> _flag_descriptorWritePending;
    kvn::safe_map<OrbJNI::Object<OrbJNI::GlobalRef, jobject>, FlagData, OrbJNI::ObjectComparator<OrbJNI::GlobalRef, jobject>> _flag_descriptorReadPending;
    FlagData _flag_mtuChangePending;

    // Static JNI resources managed by Registrar
    static const OrbJNI::JNIDescriptor descriptor;
    static const OrbJNI::AutoRegister<BluetoothGattCallback> registrar;
};

}  // namespace Bridge
}  // namespace Android
}  // namespace OrbBle

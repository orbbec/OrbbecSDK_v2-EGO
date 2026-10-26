#pragma once

#include <orbble/Types.h>
#include <string>
#include "orbjni/Common.hpp"
#include "orbjni/Registry.hpp"

namespace OrbBle {
namespace Android {

class BluetoothGattDescriptor {
    // See: https://developer.android.com/reference/android/bluetooth/BluetoothGattDescriptor
  public:
    BluetoothGattDescriptor();
    BluetoothGattDescriptor(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj);
    virtual ~BluetoothGattDescriptor() = default;

    std::string getUuid();

    std::vector<uint8_t> getValue();
    bool setValue(const std::vector<uint8_t>& value);

    OrbJNI::Object<OrbJNI::GlobalRef, jobject> getObject() const { return _obj; }

    static const std::string CLIENT_CHARACTERISTIC_CONFIG;
    static const std::vector<uint8_t> DISABLE_NOTIFICATION_VALUE;
    static const std::vector<uint8_t> ENABLE_NOTIFICATION_VALUE;
    static const std::vector<uint8_t> ENABLE_INDICATION_VALUE;

  private:
    // Underlying JNI object - Use OrbJNI::Object with GlobalRef
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> _obj;

    // Static JNI resources managed by Registrar
    static OrbJNI::GlobalRef<jclass> _cls;
    static jmethodID _method_getUuid;
    static jmethodID _method_getValue;
    static jmethodID _method_setValue;

    // JNI descriptor for auto-registration
    static const OrbJNI::JNIDescriptor descriptor;
    static const OrbJNI::AutoRegister<BluetoothGattDescriptor> registrar;
};

}  // namespace Android
}  // namespace OrbBle

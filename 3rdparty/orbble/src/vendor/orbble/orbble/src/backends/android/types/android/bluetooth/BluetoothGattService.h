#pragma once

#include <string>
#include <vector>
#include "BluetoothGattCharacteristic.h"
#include "orbjni/Common.hpp"
#include "orbjni/Registry.hpp"

namespace OrbBle {
namespace Android {

class BluetoothGattService {
  public:
    BluetoothGattService();
    BluetoothGattService(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj);

    //    bool addCharacteristic(BluetoothGattCharacteristic characteristic);
    //    bool addService(BluetoothGattService service);
    //    BluetoothGattCharacteristic getCharacteristic(std::string uuid);
    std::vector<BluetoothGattCharacteristic> getCharacteristics();
    //    std::vector<BluetoothGattService> getIncludedServices(); // TODO: This might be necessary if we don't see the
    //    secondary services in some other way.
    int getInstanceId();
    int getType();
    std::string getUuid();

    OrbJNI::Object<OrbJNI::GlobalRef, jobject> getObject() const { return _obj; }

  private:
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> _obj;
    static OrbJNI::GlobalRef<jclass> _cls;
    static jmethodID _method_addCharacteristic;
    static jmethodID _method_addService;
    static jmethodID _method_getCharacteristic;
    static jmethodID _method_getCharacteristics;
    static jmethodID _method_getIncludedServices;
    static jmethodID _method_getInstanceId;
    static jmethodID _method_getType;
    static jmethodID _method_getUuid;

    // JNI descriptor for auto-registration
    static const OrbJNI::JNIDescriptor descriptor;
    static const OrbJNI::AutoRegister<BluetoothGattService> registrar;
};

}  // namespace Android
}  // namespace OrbBle

#include "ParcelUUID.h"

namespace OrbBle {
namespace Android {

// Static members definition
OrbJNI::GlobalRef<jclass> ParcelUUID::_cls;
jmethodID ParcelUUID::_method_getUuid = nullptr;

// JNI Descriptor for ParcelUUID
const OrbJNI::JNIDescriptor ParcelUUID::descriptor{
    "android/os/ParcelUuid",                             // Java class name
    &_cls,                                               // Pointer to store the jclass
    {                                                    // Methods to preload
     {"getUuid", "()Ljava/util/UUID;", &_method_getUuid}
    }};

// Auto-register the class with OrbJNI
const OrbJNI::AutoRegister<ParcelUUID> ParcelUUID::registrar{&descriptor};

ParcelUUID::ParcelUUID() : _obj() {}

ParcelUUID::ParcelUUID(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj) : _obj(obj) {}

UUID ParcelUUID::getUuid() {
    if (!_obj) throw std::runtime_error("ParcelUUID is not initialized");
    OrbJNI::Object<OrbJNI::LocalRef, jobject> java_uuid_obj = _obj.call_object_method(_method_getUuid);
    return UUID(java_uuid_obj);
}

}  // namespace Android
}  // namespace OrbBle
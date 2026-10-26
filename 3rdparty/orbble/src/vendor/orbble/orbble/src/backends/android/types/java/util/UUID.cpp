#include "UUID.h"

namespace OrbBle {
namespace Android {

OrbJNI::GlobalRef<jclass> UUID::_cls;
jmethodID UUID::_method_toString = nullptr;

const OrbJNI::JNIDescriptor UUID::descriptor{"java/util/UUID",  // Java class name
                                                &_cls,             // Pointer to store the jclass
                                                {                  // Methods to preload
                                                 {"toString", "()Ljava/lang/String;", &_method_toString}}};

const OrbJNI::AutoRegister<UUID> UUID::registrar{&descriptor};

UUID::UUID() : _obj() {}

UUID::UUID(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj) : _obj(obj) {}

std::string UUID::toString() {
    if (!_obj) throw std::runtime_error("UUID is not initialized");
    return _obj.call_string_method(_method_toString);
}

}  // namespace Android
}  // namespace OrbBle
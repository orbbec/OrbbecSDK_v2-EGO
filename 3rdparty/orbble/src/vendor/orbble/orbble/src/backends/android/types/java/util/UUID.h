#pragma once

#include "orbjni/Common.hpp"
#include "orbjni/Registry.hpp"

namespace OrbBle {
namespace Android {

class UUID {
  public:
    UUID();
    UUID(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj);

    std::string toString();

    jobject get() const { return _obj.get(); }  // TODO: Remove once nothing uses this

  private:
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> _obj;

    static OrbJNI::GlobalRef<jclass> _cls;
    static jmethodID _method_toString;

    static const OrbJNI::JNIDescriptor descriptor;
    static const OrbJNI::AutoRegister<UUID> registrar;
};

}  // namespace Android
}  // namespace OrbBle

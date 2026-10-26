#pragma once

#include "types/java/util/UUID.h"
#include "orbjni/Common.hpp"
#include "orbjni/Registry.hpp"

namespace OrbBle {
namespace Android {

class ParcelUUID {
  public:
    ParcelUUID();
    ParcelUUID(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj);

    UUID getUuid();

    jobject get() const { return _obj.get(); }  // TODO: Remove once nothing uses this

  private:
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> _obj;

    static OrbJNI::GlobalRef<jclass> _cls;
    static jmethodID _method_getUuid;

    static const OrbJNI::JNIDescriptor descriptor;
    static const OrbJNI::AutoRegister<ParcelUUID> registrar;
};

}  // namespace Android
}  // namespace OrbBle

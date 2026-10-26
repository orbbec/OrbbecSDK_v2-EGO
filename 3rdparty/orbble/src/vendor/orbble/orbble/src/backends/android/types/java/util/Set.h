#pragma once

#include "orbjni/Common.hpp"
#include "orbjni/Registry.hpp"
#include "Iterator.h"
#include <vector>

namespace OrbBle {
namespace Android {
class Set {
  public:
    Set(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj);

    Iterator iterator();

  private:
    // Static JNI resources managed by Registrar
    static OrbJNI::GlobalRef<jclass> _cls;
    static jmethodID _method_iterator;

    // JNI descriptor for auto-registration
    static const OrbJNI::JNIDescriptor descriptor;
    static const OrbJNI::AutoRegister<Set> registrar;

    OrbJNI::Object<OrbJNI::GlobalRef, jobject> _obj;
};
}  // namespace Android
}  // namespace OrbBle
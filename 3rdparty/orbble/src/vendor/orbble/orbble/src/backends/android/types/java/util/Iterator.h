#pragma once

#include "orbjni/Common.hpp"
#include "orbjni/Registry.hpp"
#include <vector>

namespace OrbBle {
namespace Android {

class Iterator {
  public:
    Iterator(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj);

    bool hasNext();
    OrbJNI::Object<OrbJNI::LocalRef> next();

  private:
    static OrbJNI::GlobalRef<jclass> _cls;
    static jmethodID _method_hasNext;
    static jmethodID _method_next;

    static const OrbJNI::JNIDescriptor descriptor;
    static const OrbJNI::AutoRegister<Iterator> registrar;

    OrbJNI::Object<OrbJNI::GlobalRef, jobject> _obj;
};
}  // namespace Android
}  // namespace OrbBle
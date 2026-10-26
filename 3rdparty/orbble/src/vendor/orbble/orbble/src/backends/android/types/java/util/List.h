#pragma once

#include "orbjni/Common.hpp"
#include "orbjni/Registry.hpp"
#include "Iterator.h"
#include <vector>

namespace OrbBle {
namespace Android {

class List {
  public:
    List(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj);

    Iterator iterator();

  private:
    static OrbJNI::GlobalRef<jclass> _cls;
    static jmethodID _method_iterator;

    static const OrbJNI::JNIDescriptor descriptor;
    static const OrbJNI::AutoRegister<List> registrar;

    OrbJNI::Object<OrbJNI::GlobalRef, jobject> _obj;
};
}  // namespace Android
}  // namespace OrbBle
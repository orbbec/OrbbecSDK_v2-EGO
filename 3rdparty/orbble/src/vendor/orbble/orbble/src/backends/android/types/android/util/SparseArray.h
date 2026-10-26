#pragma once

#include "orbjni/Common.hpp"
#include "orbjni/Registry.hpp"

namespace OrbBle {
namespace Android {

class SparseArrayBase {
  public:
    // Static JNI resources managed by Registrar
    static OrbJNI::GlobalRef<jclass> _cls;
    static jmethodID _method_size;
    static jmethodID _method_keyAt;
    static jmethodID _method_valueAt;

    // JNI descriptor for auto-registration
    static const OrbJNI::JNIDescriptor descriptor;
    static const OrbJNI::AutoRegister<SparseArrayBase> registrar;
};

template <typename T>
class SparseArray : public SparseArrayBase {
  public:
    SparseArray();
    SparseArray(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj);

    int size();
    int keyAt(int index);
    T valueAt(int index);

  private:
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> _obj;
};

}  // namespace Android
}  // namespace OrbBle

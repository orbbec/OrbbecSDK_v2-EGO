#pragma once

#include "orbjni/Common.hpp"
#include "orbjni/Registry.hpp"

#include "types/java/util/UUID.h"
#include <map>
#include <vector>
#include "kvn/kvn_bytearray.h"
#include "types/android/os/ParcelUUID.h"
#include "types/android/util/SparseArray.h"

namespace OrbBle {
namespace Android {

class ScanRecord {
  public:
    ScanRecord(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj);

    std::vector<std::string> getServiceUuids();
    std::map<uint16_t, kvn::bytearray> getManufacturerData();

    std::string toString();

  private:
    // Underlying JNI object
    OrbJNI::Object<OrbJNI::GlobalRef, jobject> _obj;

    // Static JNI resources managed by Registrar
    static OrbJNI::GlobalRef<jclass> _cls;
    static jmethodID _method_getServiceUuids;
    static jmethodID _method_getManufacturerData;
    static jmethodID _method_toString;

    // JNI descriptor for auto-registration
    static const OrbJNI::JNIDescriptor descriptor;
    static const OrbJNI::AutoRegister<ScanRecord> registrar;
};

}  // namespace Android
}  // namespace OrbBle
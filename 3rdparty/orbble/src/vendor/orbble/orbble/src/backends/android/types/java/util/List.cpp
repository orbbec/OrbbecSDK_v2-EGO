#include "List.h"
#include "Iterator.h"

namespace OrbBle {
namespace Android {

OrbJNI::GlobalRef<jclass> List::_cls;
jmethodID List::_method_iterator = nullptr;

const OrbJNI::JNIDescriptor List::descriptor{
    "java/util/List", // Java class name
    &_cls,            // Where to store the jclass
    {                 // Methods to preload
     {"iterator", "()Ljava/util/Iterator;", &_method_iterator}
    }
};

const OrbJNI::AutoRegister<List> List::registrar{&descriptor};

List::List(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj) : _obj(obj) {}

Iterator List::iterator() {
    if (!_obj) throw std::runtime_error("List is not initialized");
    OrbJNI::Object<OrbJNI::LocalRef> iterator_obj = _obj.call_object_method(_method_iterator);
    return Iterator(iterator_obj.to_global());
}

}  // namespace Android
}  // namespace OrbBle
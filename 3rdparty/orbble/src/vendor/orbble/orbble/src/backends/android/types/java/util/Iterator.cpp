#include "Iterator.h"

namespace OrbBle {
namespace Android {

// Define static JNI resources
OrbJNI::GlobalRef<jclass> Iterator::_cls;
jmethodID Iterator::_method_hasNext = nullptr;
jmethodID Iterator::_method_next = nullptr;

// Define the JNI descriptor
const OrbJNI::JNIDescriptor Iterator::descriptor{
    "java/util/Iterator",             // Java class name
    &_cls,                            // Where to store the jclass
    {                                 // Methods to preload
     {"hasNext", "()Z", &_method_hasNext},
     {"next", "()Ljava/lang/Object;", &_method_next}
    }
};

const OrbJNI::AutoRegister<Iterator> Iterator::registrar{&descriptor};

Iterator::Iterator(OrbJNI::Object<OrbJNI::GlobalRef, jobject> obj) : _obj(obj) {}

bool Iterator::hasNext() {
    if (!_obj) throw std::runtime_error("Iterator is not initialized");
    return _obj.call_boolean_method(_method_hasNext);
}

OrbJNI::Object<OrbJNI::LocalRef> Iterator::next() {
    if (!_obj) throw std::runtime_error("Iterator is not initialized");
    return _obj.call_object_method(_method_next);
}

}  // namespace Android
}  // namespace OrbBle
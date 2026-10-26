#include "orbble/Advanced.h"

#if defined(_WIN32)
namespace OrbBle::Advanced::Windows {}

#endif

#if TARGET_OS_OSX
namespace OrbBle::Advanced::MacOS {}

#endif

#if TARGET_OS_IOS
namespace OrbBle::Advanced::iOS {}

#endif

#if defined(__ANDROID__)

#include "orbjni/VM.hpp"

namespace OrbBle::Advanced::Android {

JavaVM* get_jvm() { return OrbJNI::VM::jvm(); }
void set_jvm(JavaVM* jvm) { OrbJNI::VM::jvm(jvm); }

}  // namespace OrbBle::Advanced::Android

#endif

#if defined(__linux__) && !defined(__ANDROID__)
namespace OrbBle::Advanced::Linux {}

#endif
#include <orbble/Utils.h>
#if ORBBLE_BACKEND_MACOS || ORBBLE_BACKEND_IOS
#include "TargetConditionals.h"
#endif

namespace OrbBle {

OperatingSystem get_operating_system() {
#ifdef _WIN32
    return OperatingSystem::WINDOWS;
#elif TARGET_OS_OSX
    return OperatingSystem::MACOS;
#elif TARGET_OS_IOS
    return OperatingSystem::IOS;
#elif __ANDROID__
#ifdef ANDROID
#undef ANDROID
#endif
    return OperatingSystem::ANDROID;
#elif __linux__
    return OperatingSystem::LINUX;
#endif
}

std::string get_orbble_version() { return ORBBLE_VERSION; }

}  // namespace OrbBle

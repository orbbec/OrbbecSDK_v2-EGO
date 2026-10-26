#pragma once

#include <orbble/export.h>

#if __APPLE__
#include "TargetConditionals.h"
#endif

/**
 * Advanced Features
 *
 * The functions presented in this namespace are OS-specific backdoors that are
 * not part of the standard OrbBle API, which allow the user to access
 * low-level details of the implementation for advanced use cases.
 *
 * These functions should be used with caution.
 */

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

#include <jni.h>

namespace OrbBle::Advanced::Android {

JavaVM* ORBBLE_EXPORT get_jvm();
void ORBBLE_EXPORT set_jvm(JavaVM* jvm);

}  // namespace OrbBle::Advanced::Android

#endif

#if defined(__linux__) && !defined(__ANDROID__)
namespace OrbBle::Advanced::Linux {}

#endif
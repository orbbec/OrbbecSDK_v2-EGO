#include "platform/BackendFactory.h"

#if defined(ORBBLE_HAS_VENDOR_BACKEND) && defined(ORBBLE_HAS_NATIVE_BACKEND)
#error "A product compiles exactly one BLE backend: vendor or native, never both."
#endif

#if defined(ORBBLE_HAS_VENDOR_BACKEND)
#include "platform/vendor/VendorBackend.h"
#elif defined(ORBBLE_NATIVE_PLATFORM_WINDOWS)
#include "platform/windows/WinRtBackend.h"
#elif defined(ORBBLE_NATIVE_PLATFORM_LINUX)
#include "platform/linux/LinuxBackend.h"
#elif defined(ORBBLE_NATIVE_PLATFORM_ANDROID)
#include "platform/android/AndroidBackend.h"
#elif defined(ORBBLE_NATIVE_PLATFORM_APPLE)
#include "platform/apple/AppleBackend.h"
#endif

namespace orb::ble {
// The backend is chosen at compile time from the platform target that CMake
// selected. There is no run-time probe and no fallback to another implementation:
// a product that was configured for a backend without an implementation fails the
// configure instead of silently degrading.
BackendPtr CreateBackend() {
#if defined(ORBBLE_HAS_VENDOR_BACKEND)
    return CreateVendorBackend();
#elif defined(ORBBLE_NATIVE_PLATFORM_WINDOWS)
    return CreateWindowsBackend();
#elif defined(ORBBLE_NATIVE_PLATFORM_LINUX)
    return CreateLinuxBackend();
#elif defined(ORBBLE_NATIVE_PLATFORM_ANDROID)
    return CreateAndroidBackend();
#elif defined(ORBBLE_NATIVE_PLATFORM_APPLE)
    return CreateAppleBackend();
#else
    throw BleError(ErrorCode::NotSupported,
                   "No production BLE backend compiled; inject a backend for offline checks.");
#endif
}
}  // namespace orb::ble

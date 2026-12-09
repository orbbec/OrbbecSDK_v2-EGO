add_library(OmniBleAndroidBridge OBJECT OmniBleAndroidBridge.cpp)
target_include_directories(OmniBleAndroidBridge PRIVATE
    "${OMNIBLE_PUBLIC_INCLUDE_ROOT}"
    "${PROJECT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}")
omnible_configure_target(OmniBleAndroidBridge STANDARD ${OMNIBLE_CXX_STANDARD})

# The C API's Android paths (omnible_android_initialize_java_vm, the runtime
# readiness probe) and the platform backend's AndroidBackend.cpp call into the
# bridge, so the object compiles into libOmniBle. The bridge header marks its
# entry points with default visibility, which lets obsensor_jni — linked
# against libOrbbecSDK — resolve the same functions. One copy of the bridge also
# means one copy of its JNI globals (the registered JavaVM and bridge object).
add_library(OmniBle::AndroidBridge ALIAS OmniBleAndroidBridge)

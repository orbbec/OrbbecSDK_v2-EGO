add_library(OmniBleAndroidBridge OBJECT OmniBleAndroidBridge.cpp)
target_include_directories(OmniBleAndroidBridge PRIVATE
    "${OMNIBLE_PUBLIC_INCLUDE_ROOT}"
    "${PROJECT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}")
omnible_configure_target(OmniBleAndroidBridge STANDARD ${OMNIBLE_CXX_STANDARD})

# The C API's Android paths (OmniBle_Android_InitializeJavaVM, the runtime
# readiness probe) and the platform backend's AndroidBackend.cpp call into the
# bridge, so the object compiles into libOmniBle. The bridge header marks its
# entry points with default visibility, which lets OmniBleJni.so — linked
# against libOmniBle — resolve the same functions. One copy of the bridge also
# means one copy of its JNI globals (the registered JavaVM and bridge object).
add_library(OmniBle::AndroidBridge ALIAS OmniBleAndroidBridge)

# The JNI wrapper compiles against the platform backend and the self-developed
# bridge header.
add_library(OmniBleJni SHARED OmniBleJni.cpp)
target_include_directories(OmniBleJni PRIVATE
    "${OMNIBLE_PUBLIC_INCLUDE_ROOT}"
    "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(OmniBleJni PRIVATE OmniBle::OmniBle log)
target_compile_definitions(OmniBleJni PRIVATE OMNIBLE_HAS_ANDROID_BRIDGE=1)
target_link_options(OmniBleJni PRIVATE "-Wl,-z,max-page-size=16384")
omnible_configure_target(OmniBleJni STANDARD ${OMNIBLE_CXX_STANDARD})
install(TARGETS OmniBleJni LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})

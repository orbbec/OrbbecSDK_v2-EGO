add_library(OrbBleAndroidBridge OBJECT OrbBleAndroidBridge.cpp)
target_include_directories(OrbBleAndroidBridge PRIVATE
    "${PROJECT_SOURCE_DIR}/include"
    "${PROJECT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}")
orbble_configure_target(OrbBleAndroidBridge STANDARD ${ORBBLE_CXX_STANDARD})

# The C API's Android paths (OrbBle_Android_InitializeJavaVM, the runtime
# readiness probe) and the platform backend's AndroidBackend.cpp call into the
# bridge, so the object compiles into libOrbBle. The bridge header marks its
# entry points with default visibility, which lets OrbBleJni.so — linked
# against libOrbBle — resolve the same functions. One copy of the bridge also
# means one copy of its JNI globals (the registered JavaVM and bridge object).
add_library(OrbBle::AndroidBridge ALIAS OrbBleAndroidBridge)

# The JNI wrapper compiles against the platform backend and the self-developed
# bridge header.
add_library(OrbBleJni SHARED OrbBleJni.cpp)
target_include_directories(OrbBleJni PRIVATE
    "${PROJECT_SOURCE_DIR}/include"
    "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(OrbBleJni PRIVATE OrbBle::OrbBle log)
target_compile_definitions(OrbBleJni PRIVATE ORBBLE_HAS_ANDROID_BRIDGE=1)
target_link_options(OrbBleJni PRIVATE "-Wl,-z,max-page-size=16384")
orbble_configure_target(OrbBleJni STANDARD ${ORBBLE_CXX_STANDARD})
install(TARGETS OrbBleJni LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})

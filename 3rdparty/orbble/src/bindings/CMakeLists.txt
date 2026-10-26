# Public product assembly.
#
# One product compiles and links exactly one backend: whatever OrbBle::Platform
# selected at configure time. Nothing here falls back to another implementation at
# run time, and a platform without an implementation fails the configure instead.
add_subdirectory(c)

if(ANDROID)
    target_compile_definitions(OrbBle PRIVATE ORBBLE_ANDROID)
    # 16 KB page size devices require every shipped .so to be aligned accordingly.
    target_link_options(OrbBle PRIVATE "-Wl,-z,max-page-size=16384")
    target_link_libraries(OrbBle PRIVATE log)
    add_subdirectory(android "${PROJECT_BINARY_DIR}/bindings/android")
elseif(APPLE)
    # Transitional: the availability probe still lives in src/fallback and moves
    # into the Apple backend with the A phase.
    target_sources(OrbBle PRIVATE
        "${PROJECT_SOURCE_DIR}/src/fallback/AppleBluetoothDiagnostics.mm")
    target_compile_options(OrbBle PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
    find_library(_orb_foundation Foundation REQUIRED)
    find_library(_orb_corebluetooth CoreBluetooth REQUIRED)
    target_link_libraries(OrbBle PRIVATE ${_orb_foundation} ${_orb_corebluetooth})
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        set_target_properties(OrbBle PROPERTIES MACOSX_RPATH ON INSTALL_NAME_DIR "@rpath")
    endif()
endif()

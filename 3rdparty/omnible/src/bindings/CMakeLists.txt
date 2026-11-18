# Public product assembly.
#
# One product compiles and links exactly one backend: whatever OmniBle::Platform
# selected at configure time. Nothing here falls back to another implementation at
# run time, and a platform without an implementation fails the configure instead.
add_subdirectory(c)

if(ANDROID)
    target_compile_definitions(OmniBle PRIVATE OMNIBLE_ANDROID)
    # 16 KB page size devices require every shipped .so to be aligned accordingly.
    target_link_options(OmniBle PRIVATE "-Wl,-z,max-page-size=16384")
    target_link_libraries(OmniBle PRIVATE log)
    add_subdirectory(android "${PROJECT_BINARY_DIR}/bindings/android")
elseif(APPLE)
    # Transitional: the availability probe still lives in src/fallback and moves
    # into the Apple backend with the A phase.
    target_sources(OmniBle PRIVATE
        "${PROJECT_SOURCE_DIR}/src/fallback/AppleBluetoothDiagnostics.mm")
    target_compile_options(OmniBle PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
    find_library(_omnible_foundation Foundation REQUIRED)
    find_library(_omnible_corebluetooth CoreBluetooth REQUIRED)
    target_link_libraries(OmniBle PRIVATE ${_omnible_foundation} ${_omnible_corebluetooth})
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        set_target_properties(OmniBle PROPERTIES MACOSX_RPATH ON INSTALL_NAME_DIR "@rpath")
    endif()
endif()

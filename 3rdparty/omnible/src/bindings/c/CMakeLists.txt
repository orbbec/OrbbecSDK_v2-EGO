# OmniBle is built into the SDK shared library on every platform.  Keeping
# this target static prevents a second runtime library from being required by
# applications and makes the SDK packaging consistent across platforms.
set(_omnible_library_type STATIC)
add_library(OmniBle ${_omnible_library_type} OmniBleApi.cpp)
add_library(OmniBle::OmniBle ALIAS OmniBle)
target_include_directories(OmniBle PUBLIC
    $<BUILD_INTERFACE:${OMNIBLE_PUBLIC_INCLUDE_ROOT}>
    $<INSTALL_INTERFACE:include>)
target_link_libraries(OmniBle PRIVATE OmniBle::Session OmniBle::Protocol OmniBle::Platform)
if(OMNIBLE_BUNDLED_IN_OBSDK)
    # The static objects are linked into OrbbecSDK.  Export the public C API
    # from the final SDK shared library (especially important on Windows and
    # with -fvisibility=hidden on ELF platforms).
    target_compile_definitions(OmniBle PRIVATE OMNIBLE_BUILDING_DLL)
    # Tests and examples may still link the static target directly.  Their
    # headers must not declare the API as an imported DLL symbol.
    target_compile_definitions(OmniBle INTERFACE OMNIBLE_STATIC)
else()
    target_compile_definitions(OmniBle PUBLIC OMNIBLE_STATIC)
endif()
if(ANDROID)
    target_include_directories(OmniBle PRIVATE "${PROJECT_SOURCE_DIR}/src/bindings/android")
    target_link_libraries(OmniBle PRIVATE log)
    # The C API's JVM/bridge entry points live in the self-developed bridge
    # translation unit.
    target_link_libraries(OmniBle PRIVATE OmniBle::AndroidBridge)
endif()
set_target_properties(OmniBle PROPERTIES OUTPUT_NAME OmniBle WINDOWS_EXPORT_ALL_SYMBOLS OFF)
omnible_configure_target(OmniBle STANDARD ${OMNIBLE_CXX_STANDARD})
if(NOT OMNIBLE_BUNDLED_IN_OBSDK)
    if(OMNIBLE_EXPORT_SET)
        install(TARGETS OmniBle EXPORT ${OMNIBLE_EXPORT_SET}
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
            LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    else()
        install(TARGETS OmniBle RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
            LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    endif()
endif()
if(NOT OMNIBLE_BUNDLED_IN_OBSDK)
    install(FILES "${OMNIBLE_PUBLIC_INCLUDE_ROOT}/libobsensor/h/OmniBle.h"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/libobsensor/h")
    install(FILES "${OMNIBLE_PUBLIC_INCLUDE_ROOT}/libobsensor/hpp/OmniBle.hpp"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/libobsensor/hpp")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "iOS" AND NOT OMNIBLE_BUNDLED_IN_OBSDK)
    if(OMNIBLE_EXPORT_SET)
        install(TARGETS omnible_session omnible_protocol omnible_platform
            EXPORT ${OMNIBLE_EXPORT_SET}
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    else()
        install(TARGETS omnible_session omnible_protocol omnible_platform
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    endif()
endif()

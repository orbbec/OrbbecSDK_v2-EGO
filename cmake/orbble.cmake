# Copyright (c) Orbbec Inc. All Rights Reserved.
# Licensed under the MIT License.
#
# OrbBle integration for the bundled BLE provisioning library.
#
# OrbBle is an upstream project with its own build system. Two things need
# adjusting when it is built as part of the SDK:
#
#  1. The SDK turns warnings into errors (/WX on MSVC, -Werror on GCC/Clang)
#     through add_compile_options(), which is inherited by every subdirectory.
#     Upstream does not build clean under that policy (Config.h:68 trips
#     C4505), so each OrbBle target opts back out with the per-target
#     neutralising option.
#  2. Upstream points its artifacts and its demo/test targets at its own tree.
#     The SDK sets the demos and checks off, and re-points the artifacts at the
#     SDK output directories so packaging picks them up. Upstream also stamps a
#     per-configuration postfix on its internal libraries (-debug, -minsizerel,
#     ...), while every SDK module produces one unstamped name for all
#     configurations; the postfixes are cleared here for the same reason.
#
# C++ standard is not handled here: OrbBle sets cxx_std_17 per target, which is
# target-scoped and does not leak into the SDK's own C++11 targets.

set(ORBBLE_BUILD_DEMO OFF CACHE BOOL "" FORCE)
set(ORBBLE_BUILD_CHECKS OFF CACHE BOOL "" FORCE)
set(ORBBLE_BUILD_WINDOWS_CHECKS OFF CACHE BOOL "" FORCE)
set(ORBBLE_BUILD_LINUX_CHECKS OFF CACHE BOOL "" FORCE)

add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../3rdparty/orbble" "${CMAKE_BINARY_DIR}/orbble")

# orbble_vendor is the upstream backend target; it was renamed from orbble in
# OrbBle 2.0.3 to avoid clashing with the public OrbBle target on Xcode (whose
# intermediate directories are case-insensitive).
set(_ob_orbble_targets OrbBle orbble_protocol orbble_platform orbble_session orbble_vendor)
if(ANDROID)
    list(APPEND _ob_orbble_targets OrbBleJni)
endif()

foreach(_ob_orbble_target IN LISTS _ob_orbble_targets)
    if(NOT TARGET ${_ob_orbble_target})
        continue()
    endif()

    if(MSVC)
        target_compile_options(${_ob_orbble_target} PRIVATE /WX-)
    else()
        target_compile_options(${_ob_orbble_target} PRIVATE -Wno-error)
    endif()

    set_target_properties(${_ob_orbble_target} PROPERTIES
        FOLDER "dependencies"
        DEBUG_POSTFIX ""
        RELEASE_POSTFIX ""
        MINSIZEREL_POSTFIX ""
        RELWITHDEBINFO_POSTFIX ""
    )

    # global_config.cmake only owns the output tree when the SDK is the main
    # project. Embedded as a source subtree, every SDK module keeps its
    # artifacts in its own binary directory, so leave OrbBle untouched there.
    if(CMAKE_RUNTIME_OUTPUT_DIRECTORY)
        set_target_properties(${_ob_orbble_target} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
            LIBRARY_OUTPUT_DIRECTORY "${CMAKE_LIBRARY_OUTPUT_DIRECTORY}"
            ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")
        if(MSVC OR CMAKE_GENERATOR STREQUAL "Xcode")
            foreach(_ob_orbble_config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
                set_target_properties(${_ob_orbble_target} PROPERTIES
                    RUNTIME_OUTPUT_DIRECTORY_${_ob_orbble_config} "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
                    LIBRARY_OUTPUT_DIRECTORY_${_ob_orbble_config} "${CMAKE_LIBRARY_OUTPUT_DIRECTORY}"
                    ARCHIVE_OUTPUT_DIRECTORY_${_ob_orbble_config} "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")
            endforeach()
        endif()
    endif()
endforeach()

# SDK-facing alias, so consumers do not have to know the upstream target name.
if(TARGET OrbBle AND NOT TARGET ob::orbble)
    add_library(ob::orbble ALIAS OrbBle)
endif()

# The SDK ships the debug symbols of its own shared library next to the binary.
# OrbBle is a shared library in the same package, so it follows the same rule.
if(MSVC AND OB_IS_MAIN_PROJECT AND TARGET OrbBle)
    install(FILES $<TARGET_PDB_FILE:OrbBle> DESTINATION bin OPTIONAL)
endif()

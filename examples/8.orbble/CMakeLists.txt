# Copyright (c) Orbbec Inc. All Rights Reserved.
# Licensed under the MIT License.
#
# BLE Wi-Fi provisioning demos for Ego devices that are not on the network yet.
#
# These are copies of the demos shipped with the bundled OrbBle library
# (3rdparty/orbble/examples). Keep them in sync when that tree is updated: the
# upstream sources only depend on the public OrbBle/orbble.h header, so a plain
# file copy is enough.

cmake_minimum_required(VERSION 3.10)

foreach(_ob_orbble_demo IN ITEMS orbble_demo orbble_scan_demo orbble_multi_device_wifi_config)
    add_executable(ob_${_ob_orbble_demo} ${_ob_orbble_demo}.cpp)

    # OrbBle is a C++17 library; these demos use C++17 features of its headers.
    set_property(TARGET ob_${_ob_orbble_demo} PROPERTY CXX_STANDARD 17)
    set_property(TARGET ob_${_ob_orbble_demo} PROPERTY CXX_STANDARD_REQUIRED ON)

    target_link_libraries(ob_${_ob_orbble_demo} PRIVATE OrbBle::OrbBle)
    find_package(Threads REQUIRED)
    target_link_libraries(ob_${_ob_orbble_demo} PRIVATE Threads::Threads)

    # The SDK turns warnings into errors through add_compile_options(), which is
    # inherited from the root directory. These demos are copies of upstream code
    # that does not build clean under that policy, so opt back out here the same
    # way cmake/orbble.cmake does for the library targets.
    if(MSVC)
        target_compile_options(ob_${_ob_orbble_demo} PRIVATE /WX-)
    else()
        target_compile_options(ob_${_ob_orbble_demo} PRIVATE -Wno-error)
    endif()

    set_target_properties(ob_${_ob_orbble_demo} PROPERTIES FOLDER "examples")
    if(MSVC)
        set_target_properties(ob_${_ob_orbble_demo} PROPERTIES
            VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
    endif()

    install(TARGETS ob_${_ob_orbble_demo} RUNTIME DESTINATION bin)
endforeach()

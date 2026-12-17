# Copyright (c) Orbbec Inc. All Rights Reserved.
# Licensed under the MIT License.

# SDK examples using the public OmniBle C API.
cmake_minimum_required(VERSION 3.21)
find_package(Threads REQUIRED)

foreach(_ob_omnible_demo IN ITEMS omnible_demo omnible_scan_demo omnible_multi_device_wifi_config
                                  omnible_property_recording_sample)
    add_executable(ob_${_ob_omnible_demo} ${_ob_omnible_demo}.cpp)
    set_property(TARGET ob_${_ob_omnible_demo} PROPERTY CXX_STANDARD 11)
    set_property(TARGET ob_${_ob_omnible_demo} PROPERTY CXX_STANDARD_REQUIRED ON)

    # OmniBle is bundled into the SDK shared library.  Link the samples
    # exactly as downstream applications do instead of linking the private
    # static implementation target directly.
    target_link_libraries(ob_${_ob_omnible_demo} PRIVATE ob::${OB_SDK_LIB_NAME} Threads::Threads)

    if(MSVC)
        target_compile_options(ob_${_ob_omnible_demo} PRIVATE /WX-)
    else()
        target_compile_options(ob_${_ob_omnible_demo} PRIVATE -Wno-error)
    endif()

    set_target_properties(ob_${_ob_omnible_demo} PROPERTIES FOLDER "examples")
    if(MSVC)
        set_target_properties(ob_${_ob_omnible_demo} PROPERTIES
            VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
    endif()

    install(TARGETS ob_${_ob_omnible_demo} RUNTIME DESTINATION bin)
endforeach()

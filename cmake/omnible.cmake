# Copyright (c) Orbbec Inc. All Rights Reserved.
# Licensed under the MIT License.

# Build the bundled OmniBle product.
set(OMNIBLE_BUILD_PUBLIC_API ON CACHE STRING "" FORCE)
set(OMNIBLE_PUBLIC_INCLUDE_ROOT "${OB_PUBLIC_HEADERS_DIR}")
set(OMNIBLE_BUNDLED_IN_OBSDK ON)

add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../3rdparty/omnible" "${CMAKE_BINARY_DIR}/omnible")

set(OB_OMNIBLE_SRC_DIR "${CMAKE_CURRENT_LIST_DIR}/../src/omnible")
include("${OB_OMNIBLE_SRC_DIR}/CMakeLists.txt")

set(_ob_omnible_targets OmniBle omnible_protocol omnible_platform omnible_session)
if(ANDROID)
    list(APPEND _ob_omnible_targets OmniBleAndroidBridge)
endif()

foreach(_ob_omnible_target IN LISTS _ob_omnible_targets)
    if(NOT TARGET ${_ob_omnible_target})
        continue()
    endif()

    if(_ob_omnible_target STREQUAL "OmniBle")
        target_include_directories(${_ob_omnible_target} PRIVATE "${OB_OMNIBLE_SRC_DIR}")
        target_sources(${_ob_omnible_target} PRIVATE ${OB_OMNIBLE_PROPERTY_HEADERS} ${OB_OMNIBLE_PROPERTY_SOURCES})
    endif()

    # SDK-wide warnings are errors; bundled targets use their own warning policy.
    if(MSVC)
        target_compile_options(${_ob_omnible_target} PRIVATE /WX-)
    else()
        target_compile_options(${_ob_omnible_target} PRIVATE -Wno-error)
    endif()

    set_target_properties(${_ob_omnible_target} PROPERTIES
        FOLDER "dependencies"
        DEBUG_POSTFIX ""
        RELEASE_POSTFIX ""
        MINSIZEREL_POSTFIX ""
        RELWITHDEBINFO_POSTFIX "")

    if(CMAKE_RUNTIME_OUTPUT_DIRECTORY)
        set_target_properties(${_ob_omnible_target} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
            LIBRARY_OUTPUT_DIRECTORY "${CMAKE_LIBRARY_OUTPUT_DIRECTORY}"
            ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")
        if(MSVC OR CMAKE_GENERATOR STREQUAL "Xcode")
            foreach(_ob_omnible_config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
                set_target_properties(${_ob_omnible_target} PROPERTIES
                    RUNTIME_OUTPUT_DIRECTORY_${_ob_omnible_config} "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
                    LIBRARY_OUTPUT_DIRECTORY_${_ob_omnible_config} "${CMAKE_LIBRARY_OUTPUT_DIRECTORY}"
                    ARCHIVE_OUTPUT_DIRECTORY_${_ob_omnible_config} "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")
            endforeach()
        endif()
    endif()
endforeach()

if(TARGET OmniBle AND NOT TARGET ob::omnible)
    add_library(ob::omnible ALIAS OmniBle)
endif()

if(MSVC AND OB_IS_MAIN_PROJECT AND TARGET OmniBle AND NOT OMNIBLE_BUNDLED_IN_OBSDK)
    install(FILES $<TARGET_PDB_FILE:OmniBle> DESTINATION bin OPTIONAL)
endif()

# Applies the project's warning and language settings to one target.
#
# The language level is per target instead of inherited. Self-developed code
# targets C++11; a target that needs a different level asks for it explicitly
# via STANDARD <n>. The properties are PRIVATE so a stricter target cannot
# silently raise the level of a C++11 dependency.
function(orbble_configure_target target)
    set(_orb_standard "${ORBBLE_CXX_STANDARD}")
    set(_orb_args ${ARGN})
    if(_orb_args)
        list(GET _orb_args 0 _orb_keyword)
        list(GET _orb_args 1 _orb_value)
        if(NOT _orb_keyword STREQUAL "STANDARD")
            message(FATAL_ERROR "orbble_configure_target(${target}): unexpected argument '${_orb_keyword}'.")
        endif()
        set(_orb_standard "${_orb_value}")
    endif()

    set_target_properties(${target} PROPERTIES
        CXX_STANDARD ${_orb_standard}
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    if(_orb_standard GREATER_EQUAL 17)
        target_compile_definitions(${target} PRIVATE ORBBLE_CXX17=1)
    endif()
    if(APPLE)
        set_target_properties(${target} PROPERTIES
            OBJCXX_STANDARD ${_orb_standard}
            OBJCXX_STANDARD_REQUIRED ON
            OBJCXX_EXTENSIONS OFF)
    endif()

    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /EHsc /utf-8)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

# Preserve the baseline Ninja dependency-prefix detection for localized MSVC.
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
    set(_orb_launcher cmd.exe /d /c "${CMAKE_CURRENT_SOURCE_DIR}/scripts/msvc_utf8_launcher.cmd")
    set(_orb_probe "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/orbble-msvc-prefix")
    file(WRITE "${_orb_probe}.h" "\n")
    file(WRITE "${_orb_probe}.c" "#include \"orbble-msvc-prefix.h\"\n")
    execute_process(COMMAND ${_orb_launcher} "${CMAKE_CXX_COMPILER}" /nologo /showIncludes /c
        "${_orb_probe}.c" "/Fo${_orb_probe}.obj"
        ENCODING UTF-8 OUTPUT_VARIABLE _orb_output ERROR_VARIABLE _orb_error RESULT_VARIABLE _orb_result)
    string(REGEX MATCH "(^|\n)([^:\r\n]+:[^:\r\n]+:[ \t]+)" _orb_match "${_orb_output}")
    if(NOT _orb_result EQUAL 0 OR NOT _orb_match)
        message(FATAL_ERROR "Unable to detect MSVC header dependency prefix: ${_orb_output}${_orb_error}")
    endif()
    set(CMAKE_CL_SHOWINCLUDES_PREFIX "${CMAKE_MATCH_2}")
    foreach(_orb_language IN ITEMS C CXX)
        set(CMAKE_${_orb_language}_CL_SHOWINCLUDES_PREFIX "${CMAKE_CL_SHOWINCLUDES_PREFIX}")
        list(PREPEND CMAKE_${_orb_language}_COMPILER_LAUNCHER ${_orb_launcher})
    endforeach()
endif()

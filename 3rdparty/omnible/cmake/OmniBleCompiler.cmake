# Applies the project's warning and language settings to one target.
#
# The language level is per target instead of inherited. Self-developed code
# targets C++11; a target that needs a different level asks for it explicitly
# via STANDARD <n>. The properties are PRIVATE so a stricter target cannot
# silently raise the level of a C++11 dependency.
function(omnible_configure_target target)
    set(_omnible_standard "${OMNIBLE_CXX_STANDARD}")
    set(_omnible_args ${ARGN})
    if(_omnible_args)
        list(GET _omnible_args 0 _omnible_keyword)
        list(GET _omnible_args 1 _omnible_value)
        if(NOT _omnible_keyword STREQUAL "STANDARD")
            message(FATAL_ERROR "omnible_configure_target(${target}): unexpected argument '${_omnible_keyword}'.")
        endif()
        set(_omnible_standard "${_omnible_value}")
    endif()

    set_target_properties(${target} PROPERTIES
        CXX_STANDARD ${_omnible_standard}
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    if(_omnible_standard GREATER_EQUAL 17)
        target_compile_definitions(${target} PRIVATE OMNIBLE_CXX17=1)
    endif()
    if(APPLE)
        set_target_properties(${target} PROPERTIES
            OBJCXX_STANDARD ${_omnible_standard}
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
    set(_omnible_launcher cmd.exe /d /c "${PROJECT_SOURCE_DIR}/cmake/msvc_utf8_launcher.cmd")
    set(_omnible_probe "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/omnible-msvc-prefix")
    file(WRITE "${_omnible_probe}.h" "\n")
    file(WRITE "${_omnible_probe}.c" "#include \"omnible-msvc-prefix.h\"\n")
    execute_process(COMMAND ${_omnible_launcher} "${CMAKE_CXX_COMPILER}" /nologo /showIncludes /c
        "${_omnible_probe}.c" "/Fo${_omnible_probe}.obj"
        ENCODING UTF-8 OUTPUT_VARIABLE _omnible_output ERROR_VARIABLE _omnible_error RESULT_VARIABLE _omnible_result)
    string(REGEX MATCH "(^|\n)([^:\r\n]+:[^:\r\n]+:[ \t]+)" _omnible_match "${_omnible_output}")
    if(NOT _omnible_result EQUAL 0 OR NOT _omnible_match)
        message(FATAL_ERROR "Unable to detect MSVC header dependency prefix: ${_omnible_output}${_omnible_error}")
    endif()
    set(CMAKE_CL_SHOWINCLUDES_PREFIX "${CMAKE_MATCH_2}")
    foreach(_omnible_language IN ITEMS C CXX)
        set(CMAKE_${_omnible_language}_CL_SHOWINCLUDES_PREFIX "${CMAKE_CL_SHOWINCLUDES_PREFIX}")
        list(PREPEND CMAKE_${_omnible_language}_COMPILER_LAUNCHER ${_omnible_launcher})
    endforeach()
endif()

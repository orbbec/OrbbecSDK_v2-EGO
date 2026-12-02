add_library(omnible_platform STATIC BackendFactory.cpp)
add_library(OmniBle::Platform ALIAS omnible_platform)
target_include_directories(omnible_platform PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(omnible_platform PUBLIC Threads::Threads)

if(ANDROID)
    target_link_libraries(omnible_platform PRIVATE log)
endif()

if(OMNIBLE_BACKEND STREQUAL "native")
    # Android must be tested before Linux: the NDK also defines __linux__.
    if(ANDROID)
        set(_omnible_native_platform android)
    elseif(WIN32)
        set(_omnible_native_platform windows)
    elseif(APPLE)
        set(_omnible_native_platform apple)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set(_omnible_native_platform linux)
    else()
        message(FATAL_ERROR
            "OMNIBLE_BACKEND=native has no backend for ${CMAKE_SYSTEM_NAME}. "
            "Use -DOMNIBLE_BACKEND=none for core-only builds.")
    endif()
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_omnible_native_platform}/CMakeLists.txt")
        # A product never degrades to another implementation silently.
        message(FATAL_ERROR
            "OMNIBLE_BACKEND=native is not implemented for ${CMAKE_SYSTEM_NAME} yet: "
            "src/platform/${_omnible_native_platform}/ has no backend. "
            "Use -DOMNIBLE_BACKEND=none for core-only builds.")
    endif()
    target_compile_definitions(omnible_platform PRIVATE OMNIBLE_HAS_NATIVE_BACKEND=1)
    string(TOUPPER "${_omnible_native_platform}" _omnible_native_platform_upper)
    target_compile_definitions(omnible_platform PRIVATE
        "OMNIBLE_NATIVE_PLATFORM_${_omnible_native_platform_upper}=1")
    add_subdirectory(${_omnible_native_platform})
endif()

omnible_configure_target(omnible_platform STANDARD ${OMNIBLE_CXX_STANDARD})

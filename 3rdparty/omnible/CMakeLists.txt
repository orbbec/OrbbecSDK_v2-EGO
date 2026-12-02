cmake_minimum_required(VERSION 3.10)

# OmniBle adds sources and link dependencies to targets created by its
# platform/bindings subdirectories. These policies make that supported by
# the CMake 3.18 bundled with the current Android toolchain.
if(POLICY CMP0076)
    cmake_policy(SET CMP0076 NEW)
endif()
if(POLICY CMP0079)
    cmake_policy(SET CMP0079 NEW)
endif()

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" OMNIBLE_VERSION LIMIT_COUNT 1)
project(OmniBle VERSION ${OMNIBLE_VERSION} LANGUAGES C CXX)

if(NOT OMNIBLE_PUBLIC_INCLUDE_ROOT)
    get_filename_component(OMNIBLE_PUBLIC_INCLUDE_ROOT "${PROJECT_SOURCE_DIR}/../../include" ABSOLUTE)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(OmniBleOptions)
include(OmniBleCompiler)
include(GNUInstallDirs)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CROSSCOMPILING AND CMAKE_TRY_COMPILE_TARGET_TYPE STREQUAL "STATIC_LIBRARY")
    set(THREADS_PREFER_PTHREAD_FLAG TRUE)
    set(CMAKE_HAVE_LIBC_PTHREAD FALSE CACHE INTERNAL "Cross sysroot requires explicit pthread" FORCE)
endif()
find_package(Threads REQUIRED)

if(NOT OMNIBLE_BACKEND STREQUAL "none" AND NOT OMNIBLE_BACKEND STREQUAL "native")
    message(FATAL_ERROR
        "Unknown OMNIBLE_BACKEND '${OMNIBLE_BACKEND}'."
        "Use native, or none for core-only builds.")
endif()
if(OMNIBLE_BUILD_PUBLIC_API AND OMNIBLE_BACKEND STREQUAL "none")
    message(FATAL_ERROR
        "The public C / ObjC / JNI library needs a real BLE backend, but OMNIBLE_BACKEND=none builds "
        "the offline core only. Use native, or set OMNIBLE_BUILD_PUBLIC_API=OFF for "
        "core-only development.")
endif()

# Apple platforms need Objective-C++ for the CoreBluetooth backend.
if(APPLE AND NOT OMNIBLE_BACKEND STREQUAL "none")
    enable_language(OBJCXX)
endif()

add_subdirectory(src/protocol)
add_subdirectory(src/platform)
add_subdirectory(src/session)
if(OMNIBLE_BUILD_PUBLIC_API)
    add_subdirectory(src/bindings)
endif()
message(STATUS "OmniBle ${PROJECT_VERSION}: backend=${OMNIBLE_BACKEND}; public API=${OMNIBLE_BUILD_PUBLIC_API}")

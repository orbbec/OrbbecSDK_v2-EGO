cmake_minimum_required(VERSION 3.21)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" ORBBLE_VERSION LIMIT_COUNT 1)
project(OrbBle VERSION ${ORBBLE_VERSION} LANGUAGES C CXX)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(OrbBleOptions)
include(OrbBleCompiler)
include(GNUInstallDirs)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CROSSCOMPILING AND CMAKE_TRY_COMPILE_TARGET_TYPE STREQUAL "STATIC_LIBRARY")
    set(THREADS_PREFER_PTHREAD_FLAG TRUE)
    set(CMAKE_HAVE_LIBC_PTHREAD FALSE CACHE INTERNAL "Cross sysroot requires explicit pthread" FORCE)
endif()
find_package(Threads REQUIRED)

# The vendor backend always compiles Objective-C++ sources on Apple platforms, so
# the language must be available even for core-only (no public API) builds.
if(APPLE AND NOT ORBBLE_BACKEND STREQUAL "none")
    enable_language(OBJCXX)
endif()

if(ORBBLE_BACKEND STREQUAL "vendor")
    include(OrbBleVendor)
elseif(NOT ORBBLE_BACKEND STREQUAL "none" AND NOT ORBBLE_BACKEND STREQUAL "native")
    message(FATAL_ERROR "Unknown ORBBLE_BACKEND '${ORBBLE_BACKEND}'. Expected vendor, none, or native.")
endif()
if(ORBBLE_BUILD_PUBLIC_API AND ORBBLE_BACKEND STREQUAL "none")
    message(FATAL_ERROR
        "The public C / ObjC / JNI library needs a real BLE backend, but ORBBLE_BACKEND=none builds "
        "the offline core only. Use vendor or native, or set ORBBLE_BUILD_PUBLIC_API=OFF for "
        "core-only development.")
endif()

add_subdirectory(src/protocol)
add_subdirectory(src/platform)
add_subdirectory(src/session)
if(ORBBLE_BUILD_PUBLIC_API)
    add_subdirectory(src/bindings)
endif()
if(ORBBLE_BUILD_CHECKS)
    enable_testing()
    add_subdirectory(checks)
endif()
if(ORBBLE_BUILD_DEMO AND ORBBLE_BUILD_PUBLIC_API)
    add_subdirectory(examples)
endif()

message(STATUS "OrbBle ${PROJECT_VERSION}: backend=${ORBBLE_BACKEND}; public API=${ORBBLE_BUILD_PUBLIC_API}")

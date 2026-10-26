set(ORBBLE_BACKEND "vendor" CACHE STRING "BLE backend: vendor, none (offline), native")
set_property(CACHE ORBBLE_BACKEND PROPERTY STRINGS vendor none native)

# Public product switch. An empty value means "not configured" and defaults to ON.
set(ORBBLE_BUILD_PUBLIC_API "" CACHE STRING
    "Build the public C / ObjC / JNI library. Leave empty for the default (ON).")
if(NOT ORBBLE_BUILD_PUBLIC_API STREQUAL "")
    set(_orb_build_public_api "${ORBBLE_BUILD_PUBLIC_API}")
else()
    set(_orb_build_public_api ON)
endif()
if(_orb_build_public_api)
    set(_orb_build_public_api ON)
else()
    set(_orb_build_public_api OFF)
endif()
set(ORBBLE_BUILD_PUBLIC_API "${_orb_build_public_api}" CACHE STRING
    "Build the public C / ObjC / JNI library (ON/OFF)." FORCE)

option(ORBBLE_BUILD_CHECKS "Build offline architecture checks" ON)
option(ORBBLE_BUILD_WINDOWS_CHECKS "Build baseline Windows provisioning regression checks" OFF)
option(ORBBLE_BUILD_LINUX_CHECKS "Build baseline Linux BlueZ state regression checks" OFF)
option(ORBBLE_BUILD_DEMO "Build baseline desktop demos" ON)
set(ORBBLE_VENDOR_ROOT "" CACHE PATH "Vendor implementation repository root")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Objective-C++ sources use the same language level as C++ sources.
set(CMAKE_OBJCXX_STANDARD 17)
set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
set(CMAKE_OBJCXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/lib")

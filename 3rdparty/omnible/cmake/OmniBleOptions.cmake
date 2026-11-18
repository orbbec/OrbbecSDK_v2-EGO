set(OMNIBLE_BACKEND "native" CACHE STRING "BLE backend: native (production), none (offline core only)")
set_property(CACHE OMNIBLE_BACKEND PROPERTY STRINGS native none)

# Public product switch. An empty value means "not configured" and defaults to ON.
set(OMNIBLE_BUILD_PUBLIC_API "" CACHE STRING
    "Build the public C / ObjC / JNI library. Leave empty for the default (ON).")
if(NOT OMNIBLE_BUILD_PUBLIC_API STREQUAL "")
    set(_omnible_build_public_api "${OMNIBLE_BUILD_PUBLIC_API}")
else()
    set(_omnible_build_public_api ON)
endif()
if(_omnible_build_public_api)
    set(_omnible_build_public_api ON)
else()
    set(_omnible_build_public_api OFF)
endif()
set(OMNIBLE_BUILD_PUBLIC_API "${_omnible_build_public_api}" CACHE STRING
    "Build the public C / ObjC / JNI library (ON/OFF)." FORCE)

# Language level of every self-developed target. C++11 is the product
# requirement; MSVC 2019 has no /std:c++11 switch, so CMake leaves it at the
# compiler default (C++14) and the code must stay within C++11 features.
set(OMNIBLE_CXX_STANDARD "11" CACHE STRING
    "C++ standard for self-developed targets (11, 14, 17).")
set_property(CACHE OMNIBLE_CXX_STANDARD PROPERTY STRINGS 11 14 17)

# Targets set their own standard through omnible_configure_target(). The
# project-wide value is kept so third-party tooling defaults stay stable.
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

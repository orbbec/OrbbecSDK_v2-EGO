cmake_minimum_required(VERSION 3.20)

project(OrbBleAndroidJni LANGUAGES CXX)

add_subdirectory(
    "${CMAKE_CURRENT_SOURCE_DIR}/../../"
    "${CMAKE_CURRENT_BINARY_DIR}/orbble")

# The root project already defines the OrbBle and OrbBleJni targets from the
# canonical sources under src/bindings. Declaring another OrbBleJni here
# collided with that target and made the example unconfigurable on Android.
# The Kotlin files next to this file are documentation copies of the public API.

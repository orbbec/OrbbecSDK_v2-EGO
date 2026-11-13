cmake_minimum_required(VERSION 3.20)

project(OrbBleAndroidDemo LANGUAGES CXX)

get_filename_component(
    ORBBLE_ROOT
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../.."
    ABSOLUTE)

# The root project already builds OrbBleJni from src/bindings/android using
# the same source this demo used to compile locally; defining it here would be
# a duplicate target. The root's checks and desktop demos do not apply to an
# Android app build either.
set(ORBBLE_BUILD_CHECKS OFF CACHE BOOL "" FORCE)
set(ORBBLE_BUILD_DEMO OFF CACHE BOOL "" FORCE)
# ORBBLE_CXX_STANDARD is inherited from the root project (default 11).

add_subdirectory(
    "${ORBBLE_ROOT}"
    "${CMAKE_CURRENT_BINARY_DIR}/orbble")

# Keep the local copy of OrbBleJni.cpp in sync with the canonical binding; it is
# not compiled here (the root target builds it) and only exists for reference.

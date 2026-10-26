if(ORBBLE_VENDOR_ROOT STREQUAL "")
    set(ORBBLE_VENDOR_ROOT "${PROJECT_SOURCE_DIR}/src/vendor/orbble")
endif()
get_filename_component(ORBBLE_VENDOR_ROOT "${ORBBLE_VENDOR_ROOT}" ABSOLUTE)
set(ORBBLE_VENDOR_ROOT "${ORBBLE_VENDOR_ROOT}" CACHE PATH "Vendor implementation repository root" FORCE)
if(NOT EXISTS "${ORBBLE_VENDOR_ROOT}/orbble/CMakeLists.txt")
    message(FATAL_ERROR "Expected a vendor tree at ${ORBBLE_VENDOR_ROOT}/orbble. An unmodified upstream tree is not interchangeable.")
endif()
set(ORBBLE_TEST OFF CACHE BOOL "" FORCE)
set(ORBBLE_EXCLUDE_C ON CACHE BOOL "" FORCE)
set(ORBBLE_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory("${ORBBLE_VENDOR_ROOT}/orbble" "${PROJECT_BINARY_DIR}/orbble")
if(MSVC AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 19.30)
    set_property(TARGET orbble_vendor PROPERTY CXX_STANDARD 17)
    target_compile_options(orbble_vendor PRIVATE /await)
endif()
if(MSVC)
    target_compile_options(orbble_vendor PRIVATE /utf-8)
endif()

add_library(orbble_vendor_support INTERFACE)
target_link_libraries(orbble_vendor_support INTERFACE orbble::orbble Threads::Threads)
target_include_directories(orbble_vendor_support INTERFACE
    "${ORBBLE_VENDOR_ROOT}/dependencies/external"
    "${ORBBLE_VENDOR_ROOT}/dependencies/internal"
    "${ORBBLE_VENDOR_ROOT}/dependencies/internal/include")
if(WIN32)
    target_include_directories(orbble_vendor_support INTERFACE
        "${ORBBLE_VENDOR_ROOT}/orbble/src/backends/windows")
    target_link_libraries(orbble_vendor_support INTERFACE windowsapp)
    if(MSVC AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 19.30)
        target_compile_options(orbble_vendor_support INTERFACE /await)
    endif()
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(APPEND CMAKE_MODULE_PATH "${ORBBLE_VENDOR_ROOT}/cmake/find")
    find_package(DBus1 REQUIRED)
    target_include_directories(orbble_vendor_support INTERFACE ${DBus1_INCLUDE_DIRS}
        "${ORBBLE_VENDOR_ROOT}/orbbluez/include"
        "${ORBBLE_VENDOR_ROOT}/orbdbus/include"
        "${ORBBLE_VENDOR_ROOT}/orbble/src/backends/linux_legacy/include")
endif()

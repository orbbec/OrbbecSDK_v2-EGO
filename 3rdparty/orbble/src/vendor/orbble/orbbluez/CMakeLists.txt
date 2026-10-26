cmake_minimum_required(VERSION 3.21)

# Only allow Linux builds
if(NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "-- [ERROR] UNSUPPORTED SYSTEM: '${CMAKE_HOST_SYSTEM_NAME}'. OrbBluez can only be built on Linux.")
endif()

include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/prelude.cmake)

project(
    orbbluez
    VERSION ${ORBBLE_VERSION_BASE}
    DESCRIPTION "A simple C++ wrapper around Bluez with a commercially-friendly licence."
    LANGUAGES CXX
)

# Run prelude script to set up environment
include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/epilogue.cmake)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

option(ORBBLUEZ_INSTALL "Install OrbBluez targets and package files" ON)

find_package(DBus1 REQUIRED)

if(NOT DEFINED ORBDBUS_SANITIZE AND DEFINED ORBBLUEZ_SANITIZE)
    set(ORBDBUS_SANITIZE ${ORBBLUEZ_SANITIZE})
endif()

# Load all variables that would eventually need to be exposed to downstream projects
if(NOT ORBDBUS_LOG_LEVEL)
    set(ORBDBUS_LOG_LEVEL "FATAL")
endif()

if(NOT ORBBLUEZ_LOG_LEVEL)
    set(ORBBLUEZ_LOG_LEVEL "FATAL")
endif()

set(ORBBLUEZ_INCLUDE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/external)

set(ORBBLUEZ_SRC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Bluez.cpp    
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Exceptions.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Config.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Logging.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/standard/Agent.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/standard/Advertisement.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/standard/ServiceManager.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/standard/CustomRoot.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/standard/Device.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/standard/Characteristic.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/standard/Service.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/standard/Adapter.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/standard/BluezRoot.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/standard/BluezOrg.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/standard/BluezOrgBluez.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/standard/Descriptor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/interfaces/Adapter1.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/interfaces/Agent1.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/interfaces/GattDescriptor1.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/interfaces/GattCharacteristic1.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/interfaces/GattService1.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/interfaces/Device1.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/interfaces/Battery1.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/interfaces/AgentManager1.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/interfaces/GattManager1.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/interfaces/LEAdvertisement1.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/interfaces/LEAdvertisingManager1.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/advanced/Interface.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/advanced/Proxy.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/base/Connection.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/base/Exceptions.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/base/Holder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/base/Logging.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/base/Message.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/base/Path.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/base/UnixSocket.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/interfaces/Introspectable.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/interfaces/ObjectManager.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/interfaces/Properties.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/Config.cpp
)

# Configure the build targets

add_library(orbbluez ${ORBBLUEZ_SRC})
add_library(orbbluez::orbbluez ALIAS orbbluez)

set_target_properties(
    orbbluez PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES
    CXX_STANDARD 17
    POSITION_INDEPENDENT_CODE ON
    VERSION "${PROJECT_VERSION}"
    SOVERSION "${PROJECT_VERSION_MAJOR}"
    EXPORT_NAME orbbluez
    OUTPUT_NAME orbbluez
)

list(APPEND PRIVATE_COMPILE_DEFINITIONS ORBDBUS_LOG_LEVEL=${ORBDBUS_LOG_LEVEL})
list(APPEND PRIVATE_COMPILE_DEFINITIONS ORBBLUEZ_LOG_LEVEL=${ORBBLUEZ_LOG_LEVEL})

list(APPEND PRIVATE_COMPILE_DEFINITIONS FMT_HEADER_ONLY)

target_link_libraries(orbbluez PUBLIC ${DBus1_LIBRARIES})

target_include_directories(orbbluez PRIVATE ${ORBBLUEZ_INCLUDE})
target_include_directories(orbbluez PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/external)
target_include_directories(orbbluez PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/internal/include)
target_include_directories(orbbluez INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/external>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/orbbluez>)

append_sanitize_options("${ORBBLUEZ_SANITIZE}")

apply_build_options(orbbluez
    "${PRIVATE_COMPILE_DEFINITIONS}"
    "${PRIVATE_COMPILE_OPTIONS}"
    "${PRIVATE_LINK_OPTIONS}"
    "${PUBLIC_LINK_OPTIONS}")

if(ORBBLUEZ_INSTALL)
    set(ORBBLUEZ_CMAKE_INSTALL_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/orbbluez)

    configure_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/orbbluez.pc.in
                ${CMAKE_CURRENT_BINARY_DIR}/orbbluez.pc @ONLY)

    configure_package_config_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/orbbluez-config.cmake.in
        ${CMAKE_CURRENT_BINARY_DIR}/orbbluez-config.cmake
        INSTALL_DESTINATION ${ORBBLUEZ_CMAKE_INSTALL_DIR})

    write_basic_package_version_file(
        ${CMAKE_CURRENT_BINARY_DIR}/orbbluez-config-version.cmake
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion)

    install(
        TARGETS orbbluez
        EXPORT orbbluez-targets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

    install(
        EXPORT orbbluez-targets
        FILE orbbluez-targets.cmake
        NAMESPACE orbbluez::
        DESTINATION ${ORBBLUEZ_CMAKE_INSTALL_DIR})

    install(
        FILES
            ${CMAKE_CURRENT_BINARY_DIR}/orbbluez-config.cmake
            ${CMAKE_CURRENT_BINARY_DIR}/orbbluez-config-version.cmake
        DESTINATION ${ORBBLUEZ_CMAKE_INSTALL_DIR})

    install(
        DIRECTORY ${CMAKE_CURRENT_LIST_DIR}/include/orbbluez/
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/orbbluez)

    install(
        DIRECTORY ${CMAKE_CURRENT_LIST_DIR}/../dependencies/external/
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/orbbluez)

    install(
        DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/include/orbdbus/
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/orbdbus)

    install(
        FILES ${CMAKE_CURRENT_BINARY_DIR}/orbbluez.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
endif()

if(ORBBLUEZ_TEST)
    find_package(Python3 COMPONENTS Development REQUIRED)
    find_package(GTest REQUIRED)

    add_executable(orbbluez_test
        ${CMAKE_CURRENT_SOURCE_DIR}/test/src/main.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/test/src/helpers/PythonRunner.cpp)

    target_compile_definitions(orbbluez_test PRIVATE FMT_HEADER_ONLY)
    target_include_directories(orbbluez_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/external)
    target_include_directories(orbbluez_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/internal/include)

    set_target_properties(orbbluez_test PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN YES
        CXX_STANDARD 17
        POSITION_INDEPENDENT_CODE ON
        WINDOWS_EXPORT_ALL_SYMBOLS ON)

    target_link_libraries(orbbluez_test PRIVATE orbbluez::orbbluez ${GTEST_LIBRARIES} ${Python3_LIBRARIES} pthread)
    target_include_directories(orbbluez_test PRIVATE ${GTEST_INCLUDE_DIRS} ${Python3_INCLUDE_DIRS})

    add_custom_command (TARGET orbbluez_test POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/test/python/ ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}
    )
endif()

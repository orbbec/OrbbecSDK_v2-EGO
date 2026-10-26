cmake_minimum_required(VERSION 3.21)

include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/prelude.cmake)

project(
    orbble
    VERSION ${ORBBLE_VERSION_BASE}
    DESCRIPTION "The ultimate fully-fledged cross-platform library for Bluetooth Low Energy (BLE)."
    LANGUAGES CXX C
)

include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/epilogue.cmake)

include(GenerateExportHeader)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

option(ORBBLE_PLAIN "Use plain version of OrbBle" OFF)
option(ORBBLE_INSTALL "Install OrbBle targets and package files" ON)

if(ORBBLE_TEST)
    message(STATUS "Building tests requires plain version of OrbBle")
    set(ORBBLE_PLAIN ON)
endif()

set(ORBBLE_PRIVATE_INCLUDES
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/builders
    ${CMAKE_CURRENT_SOURCE_DIR}/src/external
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/common
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl
    ${CMAKE_CURRENT_SOURCE_DIR}/src/frontends/safe
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/external
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/internal/include)

set(ORBBLE_SRC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/frontends/base/Advanced.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/frontends/base/Adapter.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/frontends/base/Peripheral.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/frontends/base/Service.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/frontends/base/Characteristic.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/frontends/base/Descriptor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/frontends/base/Backend.cpp

    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/common/AdapterBase.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/common/ServiceBase.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/common/CharacteristicBase.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/common/DescriptorBase.cpp

    ${CMAKE_CURRENT_SOURCE_DIR}/src/Config.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Exceptions.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Utils.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Logging.cpp

    ${CMAKE_CURRENT_SOURCE_DIR}/src/frontends/safe/AdapterSafe.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/frontends/safe/PeripheralSafe.cpp)

# Keep the internal target distinct from the public OrbBle target. Xcode uses
# case-insensitive intermediate directories, so target names differing only by
# case would otherwise overwrite each other's compilation response files.
add_library(orbble_vendor ${ORBBLE_SRC})
add_library(orbble::orbble ALIAS orbble_vendor)

set_target_properties(orbble_vendor PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS NO
    OBJCXX_STANDARD 17
    OBJCXX_STANDARD_REQUIRED YES
    OBJCXX_EXTENSIONS NO
    POSITION_INDEPENDENT_CODE ON
    VERSION "${PROJECT_VERSION}"
    SOVERSION "${PROJECT_VERSION_MAJOR}"
    EXPORT_NAME orbble
    # The public shared library target "OrbBle" produces an import lib with the
    # same name case-insensitively on Windows; keep this internal static lib
    # distinct so the two do not collide in the same build directory.
    OUTPUT_NAME orbble_vendor
    RELEASE_POSTFIX ""
    RELWITHDEBINFO_POSTFIX "-relwithdebinfo"
    MINSIZEREL_POSTFIX "-minsizerel"
    DEBUG_POSTFIX "-debug")

if(MSVC)
    # Avoid <experimental/coroutine> being triggered by winrt/base.h, which fails for MSVC 19.51+.
    set_target_properties(orbble_vendor PROPERTIES CXX_STANDARD 20)
endif()

generate_export_header(
    orbble_vendor
    BASE_NAME orbble
    EXPORT_FILE_NAME export/orbble/export.h
)

# Configure include directories for orbble
target_include_directories(orbble_vendor PRIVATE ${ORBBLE_PRIVATE_INCLUDES})
target_include_directories(orbble_vendor INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/external>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_include_directories(orbble_vendor SYSTEM PUBLIC
    $<BUILD_INTERFACE:${PROJECT_BINARY_DIR}/export>)

append_sanitize_options("${ORBBLE_SANITIZE}")

if(NOT ORBBLE_LOG_LEVEL)
    set(ORBBLE_LOG_LEVEL "INFO")
endif()

# The installed package config needs to mirror whether this build exported a
# public Threads dependency, so plain builds do not require Threads downstream.
set(ORBBLE_REQUIRES_THREADS OFF)
set(ORBBLE_REQUIRES_DBUS OFF)

list(APPEND PRIVATE_COMPILE_DEFINITIONS ORBBLE_LOG_LEVEL=ORBBLE_LOG_LEVEL_${ORBBLE_LOG_LEVEL})
list(APPEND PRIVATE_COMPILE_DEFINITIONS ORBBLE_VERSION="${ORBBLE_VERSION}")
list(APPEND PRIVATE_COMPILE_DEFINITIONS FMT_HEADER_ONLY)

if(NOT ORBBLE_TEST AND NOT ORBBLE_PLAIN)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set(ORBBLE_BACKEND_LINUX ON)
    else()
        set(ORBBLE_BACKEND_LINUX OFF)
    endif()

    if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
        set(ORBBLE_BACKEND_WINDOWS ON)
    else()
        set(ORBBLE_BACKEND_WINDOWS OFF)
    endif()

    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        set(ORBBLE_BACKEND_MACOS ON)
    else()
        set(ORBBLE_BACKEND_MACOS OFF)
    endif()

    if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        set(ORBBLE_BACKEND_IOS ON)
    else()
        set(ORBBLE_BACKEND_IOS OFF)
    endif()

    if(CMAKE_SYSTEM_NAME STREQUAL "Android")
        set(ORBBLE_BACKEND_ANDROID ON)
    else()
        set(ORBBLE_BACKEND_ANDROID OFF)
    endif()
else()
    set(ORBBLE_BACKEND_LINUX OFF)
    set(ORBBLE_BACKEND_WINDOWS OFF)
    set(ORBBLE_BACKEND_MACOS OFF)
    set(ORBBLE_BACKEND_IOS OFF)
    set(ORBBLE_BACKEND_ANDROID OFF)
endif()

target_compile_definitions(orbble_vendor PRIVATE
                        ORBBLE_BACKEND_PLAIN=$<BOOL:${ORBBLE_PLAIN}>
                        ORBBLE_BACKEND_LINUX=$<BOOL:${ORBBLE_BACKEND_LINUX}>
                        ORBBLE_BACKEND_WINDOWS=$<BOOL:${ORBBLE_BACKEND_WINDOWS}>
                        ORBBLE_BACKEND_MACOS=$<BOOL:${ORBBLE_BACKEND_MACOS}>
                        ORBBLE_BACKEND_IOS=$<BOOL:${ORBBLE_BACKEND_IOS}>
                        ORBBLE_BACKEND_ANDROID=$<BOOL:${ORBBLE_BACKEND_ANDROID}>)

# Dongl Source File Selection
set(ORBBLE_DONGL_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl/usb/UsbHelper.cpp

    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl/BackendDongl.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl/AdapterDongl.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl/PeripheralDongl.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl/serial/Protocol.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl/serial/ProtocolBase.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl/serial/Wire.cpp

    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/internal/src/nanopb/pb_common.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/internal/src/nanopb/pb_decode.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/internal/src/nanopb/pb_encode.c

    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl/protocol/d2h.pb.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl/protocol/h2d.pb.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl/protocol/basic.pb.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl/protocol/orbble.pb.c)

if(ORBBLE_PLAIN)
    list(APPEND ORBBLE_DONGL_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl/usb/UsbHelperNull.cpp)
elseif(ORBBLE_BACKEND_LINUX)
    list(APPEND ORBBLE_DONGL_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl/usb/UsbHelperLinux.cpp)
elseif(ORBBLE_BACKEND_WINDOWS)
    list(APPEND ORBBLE_DONGL_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl/usb/UsbHelperWindows.cpp)
elseif(ORBBLE_BACKEND_MACOS)
    list(APPEND ORBBLE_DONGL_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl/usb/UsbHelperApple.cpp)
elseif(ORBBLE_BACKEND_IOS)
    list(APPEND ORBBLE_DONGL_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl/usb/UsbHelperNull.cpp)
elseif(ORBBLE_BACKEND_ANDROID)
    list(APPEND ORBBLE_DONGL_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl/usb/UsbHelperNull.cpp)
endif()

# Detect the operating system and load the necessary dependencies
if(ORBBLE_PLAIN)
    message(STATUS "Plain Flavor Requested")

    target_sources(orbble_vendor PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/plain/AdapterPlain.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/plain/PeripheralPlain.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/plain/BackendPlain.cpp)
elseif(ORBBLE_BACKEND_LINUX)
    message(STATUS "Linux Host Detected")

    find_package(DBus1 REQUIRED)
    find_package(Threads REQUIRED)
    set(ORBBLE_REQUIRES_DBUS ON)
    set(ORBBLE_REQUIRES_THREADS ON)

    if(NOT ORBDBUS_LOG_LEVEL)
        set(ORBDBUS_LOG_LEVEL "FATAL")
    endif()

    if(NOT ORBBLUEZ_LOG_LEVEL)
        set(ORBBLUEZ_LOG_LEVEL "FATAL")
    endif()

    list(APPEND PRIVATE_COMPILE_DEFINITIONS ORBDBUS_LOG_LEVEL=${ORBDBUS_LOG_LEVEL})
    list(APPEND PRIVATE_COMPILE_DEFINITIONS ORBBLUEZ_LOG_LEVEL=${ORBBLUEZ_LOG_LEVEL})

    if(ORBBLE_USE_SESSION_DBUS)
        list(APPEND PRIVATE_COMPILE_DEFINITIONS ORBBLUEZ_USE_SESSION_DBUS)
    endif()

    target_sources(orbble_vendor PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux/AdapterLinux.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux/PeripheralLinux.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux/BackendBluez.cpp

        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/Bluez.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/Exceptions.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/Config.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/Logging.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/standard/Agent.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/standard/Advertisement.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/standard/ServiceManager.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/standard/CustomRoot.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/standard/Device.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/standard/Characteristic.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/standard/Service.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/standard/Adapter.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/standard/BluezRoot.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/standard/BluezOrg.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/standard/BluezOrgBluez.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/standard/Descriptor.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/interfaces/Adapter1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/interfaces/Agent1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/interfaces/GattDescriptor1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/interfaces/GattCharacteristic1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/interfaces/GattService1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/interfaces/Device1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/interfaces/Battery1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/interfaces/AgentManager1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/interfaces/GattManager1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/interfaces/LEAdvertisement1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/src/interfaces/LEAdvertisingManager1.cpp

        ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/advanced/Interface.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/advanced/Proxy.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/base/Connection.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/base/Exceptions.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/base/Holder.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/Config.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/base/Logging.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/base/Message.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/base/Path.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/base/UnixSocket.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/interfaces/Introspectable.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/interfaces/ObjectManager.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/src/interfaces/Properties.cpp

        # Legacy BlueZ backend
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/BackendBluezLegacy.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/AdapterLinuxLegacy.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/PeripheralLinuxLegacy.cpp

        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/Agent.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/Device.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/Characteristic.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/Exceptions.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/Service.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/Adapter.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/Bluez.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/BluezRoot.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/BluezOrg.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/BluezOrgBluez.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/Descriptor.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/interfaces/Adapter1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/interfaces/Agent1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/interfaces/GattDescriptor1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/interfaces/GattCharacteristic1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/interfaces/GattService1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/interfaces/Device1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/interfaces/Battery1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/interfaces/AgentManager1.cpp

        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/advanced/Interface.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/advanced/Proxy.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/base/Connection.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/base/Exceptions.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/base/Holder.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/base/Message.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/base/Path.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/src/interfaces/ObjectManager.cpp
    )

    target_link_libraries(orbble_vendor PUBLIC Threads::Threads)
    target_link_libraries(orbble_vendor PRIVATE ${DBus1_LIBRARIES})

    target_include_directories(orbble_vendor PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbbluez/include
        ${CMAKE_CURRENT_SOURCE_DIR}/../orbdbus/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/linux_legacy/include)

    set_property(TARGET orbble_vendor PROPERTY INSTALL_RPATH $ORIGIN)

elseif(ORBBLE_BACKEND_WINDOWS)
    message(STATUS "Windows Host Detected")

    set(WINVERSION_CODE 0x0A00) # Selected Windows 10 based on https://docs.microsoft.com/en-us/cpp/porting/modifying-winver-and-win32-winnt

    if (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        # Add all the special definitions for Visual Studio C++

        # /D_WIN32_WINNT -> Specifies the minimum version of Windows that the application is compatible with.
        list(APPEND PRIVATE_COMPILE_DEFINITIONS "/D_WIN32_WINNT=${WINVERSION_CODE}")
        # /D_USE_MATH_DEFINES -> Specifies that the math.h header file should be included.
        list(APPEND PRIVATE_COMPILE_DEFINITIONS "/D_USE_MATH_DEFINES")

        # /utf-8 -> Set source and executable character sets to utf-8. https://learn.microsoft.com/en-us/cpp/build/reference/utf-8-set-source-and-executable-character-sets-to-utf-8
        list(APPEND PRIVATE_COMPILE_OPTIONS "/utf-8")
        # /Gd -> Use __cdecl as the default calling convention. https://docs.microsoft.com/en-us/cpp/cpp/cdecl
        list(APPEND PRIVATE_COMPILE_OPTIONS "/Gd")
        # /EHsc -> Use the standard C++ exception handling model. https://learn.microsoft.com/en-us/cpp/build/reference/eh-exception-handling-model
        list(APPEND PRIVATE_COMPILE_OPTIONS "/EHsc")
        # /WX -> Treats all warnings as errors.
        list(APPEND PRIVATE_COMPILE_OPTIONS "/WX")
        # /W1 -> Use the lowest level of warnings, as there are some unsafe functions that MSVC doesn't like.
        # TODO: This should be removed once the warnings are fixed.
        list(APPEND PRIVATE_COMPILE_OPTIONS "/W1")
    endif()

    target_sources(orbble_vendor PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/windows/AdapterWindows.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/windows/PeripheralWindows.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/windows/BackendWinRT.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/windows/MtaManager.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/windows/Utils.cpp)

elseif(ORBBLE_BACKEND_MACOS OR ORBBLE_BACKEND_IOS)
    message(STATUS "Darwin / iOS Host Detected")

    # ARC applies to the Objective-C++ translation units only.
    target_compile_options(orbble_vendor PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
    target_link_libraries(orbble_vendor PUBLIC "-framework Foundation" "-framework CoreBluetooth" objc)

    if(ORBBLE_BACKEND_MACOS)
        target_link_libraries(orbble_vendor PUBLIC "-framework IOBluetooth" "-framework IOKit")
    endif()

    target_sources(orbble_vendor PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/macos/Utils.mm
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/macos/AdapterMac.mm
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/macos/AdapterBaseMacOS.mm
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/macos/PeripheralMac.mm
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/macos/PeripheralBaseMacOS.mm
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/macos/BackendCoreBluetooth.mm)

    set_property(TARGET orbble_vendor PROPERTY INSTALL_RPATH @loader_path)

elseif(ORBBLE_BACKEND_ANDROID)
    message(STATUS "Configuring for Android")

    include_directories(${ANDROID_NDK}/sysroot/usr/include)
    include_directories(${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android)

    #add_compile_options(-DANDROID -D__ANDROID_API__=${ANDROID_NATIVE_API_LEVEL})

    target_sources(orbble_vendor PRIVATE
        ${ORBJNI_SOURCES}
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/AdapterAndroid.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/PeripheralAndroid.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/BackendAndroid.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/bridge/BluetoothGattCallback.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/bridge/ScanCallback.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/types/android/bluetooth/BluetoothAdapter.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/types/android/bluetooth/BluetoothDevice.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/types/android/bluetooth/BluetoothGatt.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/types/android/bluetooth/BluetoothGattService.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/types/android/bluetooth/BluetoothGattCharacteristic.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/types/android/bluetooth/BluetoothGattDescriptor.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/types/android/bluetooth/le/BluetoothScanner.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/types/java/util/UUID.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/types/android/os/ParcelUUID.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/types/android/bluetooth/le/ScanRecord.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/types/android/bluetooth/le/ScanResult.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/types/android/util/SparseArray.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/types/java/util/Iterator.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/types/java/util/List.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/android/types/java/util/Set.cpp)
    set(ORBBLE_ANDROID_SYSTEM_LIBS android log)
    find_library(ORBBLE_NATIVEHELPER_LIB nativehelper)
    if(ORBBLE_NATIVEHELPER_LIB)
        list(APPEND ORBBLE_ANDROID_SYSTEM_LIBS ${ORBBLE_NATIVEHELPER_LIB})
    endif()
    target_link_libraries(orbble_vendor PUBLIC ${ORBBLE_ANDROID_SYSTEM_LIBS})
endif()

target_sources(orbble_vendor PRIVATE
    ${ORBBLE_DONGL_SOURCES})

target_include_directories(orbble_vendor PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl)

apply_build_options(orbble_vendor
    "${PRIVATE_COMPILE_DEFINITIONS}"
    "${PRIVATE_COMPILE_OPTIONS}"
    "${PRIVATE_LINK_OPTIONS}"
    "${PUBLIC_LINK_OPTIONS}")

if(ORBBLE_INSTALL)
    set(ORBBLE_CMAKE_INSTALL_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/orbble)
    set(ORBBLE_PC_REQUIRES_PRIVATE "")

    if(ORBBLE_REQUIRES_DBUS)
        set(ORBBLE_PC_REQUIRES_PRIVATE "dbus-1")
    endif()

    configure_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/orbble.pc.in
                ${CMAKE_CURRENT_BINARY_DIR}/orbble.pc @ONLY)

    configure_package_config_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/orbble-config.cmake.in
        ${CMAKE_CURRENT_BINARY_DIR}/orbble-config.cmake
        INSTALL_DESTINATION ${ORBBLE_CMAKE_INSTALL_DIR})

    write_basic_package_version_file(
        ${CMAKE_CURRENT_BINARY_DIR}/orbble-config-version.cmake
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion)

    install(
        TARGETS orbble_vendor
        EXPORT orbble-targets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

    install(
        EXPORT orbble-targets
        FILE orbble-targets.cmake
        NAMESPACE orbble::
        DESTINATION ${ORBBLE_CMAKE_INSTALL_DIR})

    install(
        FILES
            ${CMAKE_CURRENT_BINARY_DIR}/orbble-config.cmake
            ${CMAKE_CURRENT_BINARY_DIR}/orbble-config-version.cmake
        DESTINATION ${ORBBLE_CMAKE_INSTALL_DIR})

    install(
        DIRECTORY ${CMAKE_CURRENT_LIST_DIR}/include/orbble/
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/orbble)

    install(
        FILES
            ${CMAKE_CURRENT_LIST_DIR}/../dependencies/external/kvn/kvn_bytearray.h
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/orbble/kvn)

    install(
        DIRECTORY ${PROJECT_BINARY_DIR}/export/orbble/
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/orbble)

    install(
        FILES ${CMAKE_CURRENT_BINARY_DIR}/orbble.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
endif()

if(ORBBLE_TEST)
    message(STATUS "Building Tests")
    find_package(GTest REQUIRED)

    add_executable(orbble_test
        ${CMAKE_CURRENT_SOURCE_DIR}/test/src/main.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/test/src/test_utils.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/test/src/test_bytearray.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/test/src/test_buffer_overflow.cpp)
    set_target_properties(orbble_test PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN YES
        CXX_STANDARD 17
        POSITION_INDEPENDENT_CODE ON
        WINDOWS_EXPORT_ALL_SYMBOLS ON)

    target_include_directories(orbble_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backends/dongl
        ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/internal/include)

    target_link_libraries(orbble_test PRIVATE orbble::orbble GTest::gtest)
endif()

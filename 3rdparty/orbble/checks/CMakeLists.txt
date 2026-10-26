add_executable(ArchitectureChecks ArchitectureChecks.cpp)
target_link_libraries(ArchitectureChecks PRIVATE OrbBle::Session OrbBle::Protocol)
orbble_configure_target(ArchitectureChecks)
if(ORBBLE_BACKEND STREQUAL "vendor")
    target_compile_definitions(ArchitectureChecks PRIVATE ORBBLE_EXPECT_VENDOR)
endif()
add_test(NAME ArchitectureChecks COMMAND ArchitectureChecks)
set_tests_properties(ArchitectureChecks PROPERTIES TIMEOUT 20)

# Public contract checks. They compile the real C API against fake platform
# implementations, so they must build for every backend and must not depend on a
# vendor-only include or builder.
if(ORBBLE_BUILD_PUBLIC_API)
    add_executable(CAbiChecks CAbiChecks.c)
    target_link_libraries(CAbiChecks PRIVATE OrbBle::OrbBle)
    add_test(NAME CAbiChecks COMMAND CAbiChecks)
    set_tests_properties(CAbiChecks PROPERTIES WORKING_DIRECTORY "$<TARGET_FILE_DIR:OrbBle>")

    add_executable(PublicRoutingChecks session/PublicRoutingChecks.cpp)
    target_compile_definitions(PublicRoutingChecks PRIVATE ORBBLE_BUILDING_DLL)
    target_include_directories(PublicRoutingChecks PRIVATE
        "${PROJECT_SOURCE_DIR}/include"
        "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(PublicRoutingChecks PRIVATE OrbBle::Session OrbBle::Protocol OrbBle::Platform)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # The checks embed the API source; on Linux that references the direct
        # ATT fallback, whose translation unit the main library also adds.
        target_sources(PublicRoutingChecks PRIVATE "${PROJECT_SOURCE_DIR}/src/fallback/LinuxDirectGatt.cpp")
    endif()
    if(APPLE)
        # The checks embed the API source; on Apple platforms that source uses
        # the CoreBluetooth availability probe supplied by the public library.
        target_sources(PublicRoutingChecks PRIVATE
            "${PROJECT_SOURCE_DIR}/src/fallback/AppleBluetoothDiagnostics.mm")
        target_compile_options(PublicRoutingChecks PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
        find_library(_orb_checks_foundation Foundation REQUIRED)
        find_library(_orb_checks_corebluetooth CoreBluetooth REQUIRED)
        target_link_libraries(PublicRoutingChecks PRIVATE
            ${_orb_checks_foundation} ${_orb_checks_corebluetooth})
    endif()
    if(ORBBLE_BACKEND STREQUAL "vendor")
        # Transitional: the C API still includes the vendor headers for the
        # platform fallbacks it has not moved behind the interfaces yet. The
        # dependency goes away with the W and L phases.
        target_link_libraries(PublicRoutingChecks PRIVATE orbble_vendor_support)
    endif()
    orbble_configure_target(PublicRoutingChecks)
    add_test(NAME PublicRoutingChecks COMMAND PublicRoutingChecks)
    set_tests_properties(PublicRoutingChecks PROPERTIES TIMEOUT 30)
endif()

if(ORBBLE_BACKEND STREQUAL "vendor" AND WIN32 AND ORBBLE_BUILD_WINDOWS_CHECKS)
    add_executable(WindowsProvisioningChecks vendor/WindowsProvisioningChecks.cpp)
    target_compile_definitions(WindowsProvisioningChecks PRIVATE ORBBLE_BUILDING_DLL)
    target_include_directories(WindowsProvisioningChecks PRIVATE "${PROJECT_SOURCE_DIR}/include"
        "${PROJECT_SOURCE_DIR}/src"
        "${ORBBLE_VENDOR_ROOT}/orbble/src/builders"
        "${ORBBLE_VENDOR_ROOT}/orbble/src/external"
        "${ORBBLE_VENDOR_ROOT}/orbble/src/backends/common")
    target_link_libraries(WindowsProvisioningChecks PRIVATE OrbBle::Session OrbBle::Protocol OrbBle::Platform orbble_vendor_support)
    orbble_configure_target(WindowsProvisioningChecks)
    add_test(NAME WindowsProvisioningChecks COMMAND WindowsProvisioningChecks)
    # The 6-device round-robin and argument validation cases added with the
    # batch rework push a full run past 90 s on the reference machine.
    set_tests_properties(WindowsProvisioningChecks PROPERTIES TIMEOUT 180)
endif()
if(ORBBLE_BACKEND STREQUAL "vendor" AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND ORBBLE_BUILD_LINUX_CHECKS)
    add_executable(LinuxBluezStateChecks vendor/LinuxBluezStateChecks.cpp)
    target_include_directories(LinuxBluezStateChecks PRIVATE "${PROJECT_SOURCE_DIR}/src/fallback")
    target_link_libraries(LinuxBluezStateChecks PRIVATE orbble_vendor_support)
    orbble_configure_target(LinuxBluezStateChecks)
    add_test(NAME LinuxBluezStateChecks COMMAND LinuxBluezStateChecks)
    set_tests_properties(LinuxBluezStateChecks PROPERTIES TIMEOUT 10)
endif()

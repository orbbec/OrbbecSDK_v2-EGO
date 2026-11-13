add_executable(ArchitectureChecks ArchitectureChecks.cpp)
target_link_libraries(ArchitectureChecks PRIVATE OrbBle::Session OrbBle::Protocol)
orbble_configure_target(ArchitectureChecks STANDARD ${ORBBLE_CXX_STANDARD})
if(ORBBLE_BACKEND STREQUAL "native")
    target_compile_definitions(ArchitectureChecks PRIVATE ORBBLE_EXPECT_NATIVE)
endif()
add_test(NAME ArchitectureChecks COMMAND ArchitectureChecks)
set_tests_properties(ArchitectureChecks PROPERTIES TIMEOUT 20)

# Language-level gate for self-developed sources. MSVC 2019 has no /std:c++11,
# so the compiler accepts C++14/17 constructs silently; this scan is what
# actually keeps the product code inside C++11.
if(WIN32)
    find_program(ORBBLE_POWERSHELL_EXE NAMES powershell pwsh)
    if(ORBBLE_POWERSHELL_EXE)
        add_test(NAME Cxx11Compliance
            COMMAND ${ORBBLE_POWERSHELL_EXE} -NoProfile -ExecutionPolicy Bypass
                -File "${CMAKE_CURRENT_SOURCE_DIR}/cxx11_compliance.ps1"
                -SourceRoot "${PROJECT_SOURCE_DIR}")
        set_tests_properties(Cxx11Compliance PROPERTIES TIMEOUT 120)
    else()
        message(STATUS "Cxx11Compliance check skipped: no PowerShell interpreter found.")
    endif()
endif()

# Public contract checks. They compile the real C API against fake platform
# implementations, so they must build for every backend.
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
    orbble_configure_target(PublicRoutingChecks STANDARD ${ORBBLE_CXX_STANDARD})
    add_test(NAME PublicRoutingChecks COMMAND PublicRoutingChecks)
    set_tests_properties(PublicRoutingChecks PROPERTIES TIMEOUT 30)
endif()

# Native Windows backend runtime wiring. No Bluetooth hardware is required: a
# machine without a radio must still report "unavailable" and zero adapters.
if(ORBBLE_BACKEND STREQUAL "native" AND WIN32)
    add_executable(NativeBackendSmoke windows/NativeBackendSmoke.cpp)
    target_link_libraries(NativeBackendSmoke PRIVATE OrbBle::Platform)
    orbble_configure_target(NativeBackendSmoke STANDARD ${ORBBLE_CXX_STANDARD})
    add_test(NAME NativeBackendSmoke COMMAND NativeBackendSmoke)
    set_tests_properties(NativeBackendSmoke PROPERTIES TIMEOUT 60)

    # Offline unit tests for address/GUID conversion and error mapping. They do
    # not touch a radio, so they run on every Windows CI machine.
    add_executable(WindowsSupportChecks windows/WindowsSupportChecks.cpp)
    target_link_libraries(WindowsSupportChecks PRIVATE OrbBle::Platform)
    orbble_configure_target(WindowsSupportChecks STANDARD ${ORBBLE_CXX_STANDARD})
    add_test(NAME WindowsSupportChecks COMMAND WindowsSupportChecks)
    set_tests_properties(WindowsSupportChecks PROPERTIES TIMEOUT 30)

    # Manual tool: requires a real device address, so it is built but not a test.
    add_executable(NativeBackendGatt windows/NativeBackendGatt.cpp)
    target_link_libraries(NativeBackendGatt PRIVATE OrbBle::Platform)
    orbble_configure_target(NativeBackendGatt STANDARD ${ORBBLE_CXX_STANDARD})
endif()

# Per-platform offline checks. They need no Bluetooth hardware.
if(ORBBLE_BACKEND STREQUAL "native" AND ANDROID)
    add_subdirectory(android)
endif()
if(ORBBLE_BACKEND STREQUAL "native" AND APPLE)
    add_subdirectory(apple)
endif()
if(ORBBLE_BACKEND STREQUAL "native" AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID)
    add_executable(LinuxSupportChecks linux/LinuxSupportChecks.cpp)
    target_link_libraries(LinuxSupportChecks PRIVATE OrbBle::Platform)
    orbble_configure_target(LinuxSupportChecks STANDARD ${ORBBLE_CXX_STANDARD})
    add_test(NAME LinuxSupportChecks COMMAND LinuxSupportChecks)
    set_tests_properties(LinuxSupportChecks PROPERTIES TIMEOUT 30)

    add_executable(NativeBackendSmoke linux/NativeBackendSmoke.cpp)
    target_link_libraries(NativeBackendSmoke PRIVATE OrbBle::Platform)
    orbble_configure_target(NativeBackendSmoke STANDARD ${ORBBLE_CXX_STANDARD})
    add_test(NAME NativeBackendSmoke COMMAND NativeBackendSmoke)
    set_tests_properties(NativeBackendSmoke PROPERTIES TIMEOUT 60)
endif()
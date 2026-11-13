# All demos are pure public-C-API consumers: header-only logging lives in the
# .cpp itself, so the release package (which ships no src/ tree) builds as-is.

foreach(_orb_demo IN ITEMS OrbBleDemo MultiDeviceWifiConfigDemo OrbBleScanDemo)
    add_executable(${_orb_demo} ${_orb_demo}.cpp)
    target_link_libraries(${_orb_demo} PRIVATE OrbBle::OrbBle Threads::Threads)
    # consumer for that guarantee.
    # Public C API consumers compile at C++11; the demos are the reference
    orbble_configure_target(${_orb_demo} STANDARD ${ORBBLE_CXX_STANDARD})
endforeach()

if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    include(OrbBleMacOS)

    find_library(ORBBLE_APPKIT_FRAMEWORK AppKit REQUIRED)

    # Embed a Bluetooth-usage Info.plist into each CLI demo so macOS grants the
    # runtime Bluetooth permission without a separate .app wrapper.
    orbble_configure_macos_cli_target_metadata(
        OrbBleDemo
        "com.orbble.OrbBleDemo"
        "OrbBleDemo")
    orbble_configure_macos_cli_target_metadata(
        OrbBleScanDemo
        "com.orbble.OrbBleScanDemo"
        "OrbBleScanDemo")
    orbble_configure_macos_cli_target_metadata(
        MultiDeviceWifiConfigDemo
        "com.orbble.MultiDeviceWifiConfigDemo"
        "MultiDeviceWifiConfigDemo")

    # AppKit GUI demo: scan / connect / provision / IP query from a native window.
    add_executable(OrbBleMacOSDemo MACOSX_BUNDLE
        macos-app/OrbBleMacOSDemo.mm)
    target_link_libraries(OrbBleMacOSDemo PRIVATE OrbBle::OrbBle ${ORBBLE_APPKIT_FRAMEWORK})
    target_include_directories(OrbBleMacOSDemo PRIVATE "${PROJECT_SOURCE_DIR}/include")
    target_compile_options(OrbBleMacOSDemo PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
    orbble_configure_macos_app_bundle(
        OrbBleMacOSDemo
        "com.orbble.OrbBleMacOSDemo"
        "OrbBleMacOSDemo")

    set_target_properties(OrbBleDemo OrbBleScanDemo MultiDeviceWifiConfigDemo PROPERTIES
        INSTALL_RPATH "@loader_path/../lib")
    set_target_properties(OrbBleMacOSDemo PROPERTIES
        INSTALL_RPATH "@loader_path/../../../lib")

    install(TARGETS OrbBleMacOSDemo
        BUNDLE DESTINATION .)
    install(TARGETS OrbBleDemo OrbBleScanDemo MultiDeviceWifiConfigDemo
        RUNTIME DESTINATION bin)
endif()

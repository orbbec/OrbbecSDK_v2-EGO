# macOS target metadata helpers.
#
# These functions embed a Bluetooth-usage Info.plist into command-line demo
# executables (via -sectcreate) and configure proper .app bundles for the GUI
# demo. They are no-ops on non-Darwin platforms; include this module only inside
# a Darwin guard so the codesign probe does not run elsewhere.

find_program(ORBBLE_CODESIGN_EXECUTABLE codesign)
set(ORBBLE_MACOS_CODESIGN_IDENTITY "-"
    CACHE STRING
    "Code signing identity for macOS demo executables. Use '-' for ad-hoc signing or leave empty to skip signing.")

function(orbble_sign_macos_artifact target artifact_path)
    if(ORBBLE_CODESIGN_EXECUTABLE AND NOT ORBBLE_MACOS_CODESIGN_IDENTITY STREQUAL "")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${ORBBLE_CODESIGN_EXECUTABLE}" --force --sign "${ORBBLE_MACOS_CODESIGN_IDENTITY}" "${artifact_path}"
            VERBATIM)
    endif()
endfunction()

function(orbble_configure_macos_cli_target_metadata target bundle_identifier bundle_name)
    set(ORBBLE_TARGET_BUNDLE_IDENTIFIER "${bundle_identifier}")
    set(ORBBLE_TARGET_BUNDLE_NAME "${bundle_name}")
    set(ORBBLE_TARGET_EXECUTABLE_NAME "${target}")
    set(ORBBLE_TARGET_VERSION "${PROJECT_VERSION}")
    set(ORBBLE_TARGET_BLUETOOTH_USAGE_DESCRIPTION
        "OrbBle uses Bluetooth to scan for and connect to nearby BLE devices.")
    set(ORBBLE_TARGET_INFO_PLIST
        "${CMAKE_CURRENT_BINARY_DIR}/${target}.Info.plist")

    configure_file(
        "${PROJECT_SOURCE_DIR}/cmake/macos_command_line_tool_Info.plist.in"
        "${ORBBLE_TARGET_INFO_PLIST}"
        @ONLY)

    target_link_options(${target} PRIVATE
        "-Wl,-sectcreate,__TEXT,__info_plist,${ORBBLE_TARGET_INFO_PLIST}")

    orbble_sign_macos_artifact(${target} "$<TARGET_FILE:${target}>")
endfunction()

function(orbble_configure_macos_app_bundle target bundle_identifier bundle_name)
    set(ORBBLE_APP_BUNDLE_IDENTIFIER "${bundle_identifier}")
    set(ORBBLE_APP_BUNDLE_NAME "${bundle_name}")
    set(ORBBLE_APP_EXECUTABLE_NAME "${target}")
    set(ORBBLE_APP_VERSION "${PROJECT_VERSION}")
    set(ORBBLE_APP_BLUETOOTH_USAGE_DESCRIPTION
        "OrbBle uses Bluetooth to scan for and connect to nearby BLE devices.")
    set(ORBBLE_APP_INFO_PLIST
        "${CMAKE_CURRENT_BINARY_DIR}/${target}.app.Info.plist")

    configure_file(
        "${PROJECT_SOURCE_DIR}/cmake/macos_app_Info.plist.in"
        "${ORBBLE_APP_INFO_PLIST}"
        @ONLY)

    set_target_properties(${target} PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST "${ORBBLE_APP_INFO_PLIST}"
        OUTPUT_NAME "${bundle_name}")

    orbble_sign_macos_artifact(${target} "$<TARGET_BUNDLE_DIR:${target}>")
endfunction()

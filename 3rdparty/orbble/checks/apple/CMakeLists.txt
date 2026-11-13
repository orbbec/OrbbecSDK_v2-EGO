add_executable(AppleSupportChecks AppleSupportChecks.cpp)
target_sources(AppleSupportChecks PRIVATE
    "${PROJECT_SOURCE_DIR}/src/platform/apple/CoreBluetoothSupport.cpp")
orbble_configure_target(AppleSupportChecks STANDARD ${ORBBLE_CXX_STANDARD})
add_test(NAME AppleSupportChecks COMMAND AppleSupportChecks)
set_tests_properties(AppleSupportChecks PROPERTIES TIMEOUT 30)
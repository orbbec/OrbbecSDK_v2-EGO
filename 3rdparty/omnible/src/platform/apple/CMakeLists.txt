target_sources(omnible_platform PRIVATE
    CoreBluetoothBackend.mm
    CoreBluetoothSupport.cpp)
# ARC is required: the delegate objects created by the backend are ObjC
# objects owned by C++ members, and without ARC they would never be released.
target_compile_options(omnible_platform PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
target_link_libraries(omnible_platform PRIVATE "-framework CoreBluetooth" "-framework Foundation")
# macOS exposes IOBluetooth in addition to CoreBluetooth; iOS does not.
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    target_link_libraries(omnible_platform PRIVATE "-framework IOBluetooth")
endif()
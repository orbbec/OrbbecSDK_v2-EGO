add_library(orbble_protocol STATIC BleProtocolCodec.cpp)
add_library(OrbBle::Protocol ALIAS orbble_protocol)
target_include_directories(orbble_protocol PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
orbble_configure_target(orbble_protocol STANDARD ${ORBBLE_CXX_STANDARD})

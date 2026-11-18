add_library(omnible_protocol STATIC BleProtocolCodec.cpp)
add_library(OmniBle::Protocol ALIAS omnible_protocol)
target_include_directories(omnible_protocol PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
omnible_configure_target(omnible_protocol STANDARD ${OMNIBLE_CXX_STANDARD})

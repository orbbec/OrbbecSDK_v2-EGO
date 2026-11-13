target_sources(orbble_platform PRIVATE
    AndroidBackend.cpp
    AndroidSupport.cpp)
# The backend routes every BLE call through the self-developed JNI bridge
# whose header lives in the bindings tree (compiled into OrbBle/OrbBleJni).
target_include_directories(orbble_platform PRIVATE
    "${PROJECT_SOURCE_DIR}/src/bindings/android")
target_link_libraries(orbble_platform PRIVATE log)
target_sources(omnible_platform PRIVATE
    AndroidBackend.cpp
    AndroidSupport.cpp)
# The backend routes every BLE call through the self-developed JNI bridge
# whose header lives in the bindings tree (compiled into the SDK OmniBle library).
target_include_directories(omnible_platform PRIVATE
    "${PROJECT_SOURCE_DIR}/src/bindings/android")

target_sources(omnible_platform PRIVATE
    AndroidBackend.cpp
    AndroidSupport.cpp)
# The backend routes every BLE call through the self-developed JNI bridge
# whose header lives in the bindings tree (compiled into OmniBle/OmniBleJni).
target_include_directories(omnible_platform PRIVATE
    "${PROJECT_SOURCE_DIR}/src/bindings/android")
target_link_libraries(omnible_platform PRIVATE log)
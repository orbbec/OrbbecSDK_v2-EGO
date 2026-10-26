add_library(orbble_platform STATIC BackendFactory.cpp)
add_library(OrbBle::Platform ALIAS orbble_platform)
target_include_directories(orbble_platform PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(orbble_platform PUBLIC Threads::Threads)

if(ORBBLE_BACKEND STREQUAL "vendor")
    # Transitional adapter: the only implementation that still reaches a
    # third-party BLE stack. It is never compiled into a native product.
    target_sources(orbble_platform PRIVATE vendor/VendorBackend.cpp)
    target_compile_definitions(orbble_platform PRIVATE ORBBLE_HAS_VENDOR_BACKEND=1)
    target_link_libraries(orbble_platform PRIVATE orbble_vendor_support)
elseif(ORBBLE_BACKEND STREQUAL "native")
    # Android must be tested before Linux: the NDK also defines __linux__.
    if(ANDROID)
        set(_orb_native_platform android)
    elseif(WIN32)
        set(_orb_native_platform windows)
    elseif(APPLE)
        set(_orb_native_platform apple)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set(_orb_native_platform linux)
    else()
        message(FATAL_ERROR
            "ORBBLE_BACKEND=native has no backend for ${CMAKE_SYSTEM_NAME}. "
            "Use -DORBBLE_BACKEND=vendor for the transition build or "
            "-DORBBLE_BACKEND=none for offline core checks.")
    endif()
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_orb_native_platform}/CMakeLists.txt")
        # A native product never degrades to another implementation silently.
        message(FATAL_ERROR
            "ORBBLE_BACKEND=native is not implemented for ${CMAKE_SYSTEM_NAME} yet: "
            "src/platform/${_orb_native_platform}/ has no backend. "
            "Use -DORBBLE_BACKEND=vendor for the transition build or "
            "-DORBBLE_BACKEND=none for offline core checks.")
    endif()
    target_compile_definitions(orbble_platform PRIVATE ORBBLE_HAS_NATIVE_BACKEND=1)
    string(TOUPPER "${_orb_native_platform}" _orb_native_platform_upper)
    target_compile_definitions(orbble_platform PRIVATE
        "ORBBLE_NATIVE_PLATFORM_${_orb_native_platform_upper}=1")
    add_subdirectory(${_orb_native_platform})
endif()

orbble_configure_target(orbble_platform)

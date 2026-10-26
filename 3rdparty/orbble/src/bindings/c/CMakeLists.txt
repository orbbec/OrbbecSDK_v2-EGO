set(_orb_library_type SHARED)
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(_orb_library_type STATIC)
endif()
add_library(OrbBle ${_orb_library_type} OrbBleApi.cpp)
add_library(OrbBle::OrbBle ALIAS OrbBle)
target_include_directories(OrbBle PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_include_directories(OrbBle PRIVATE
    "${PROJECT_SOURCE_DIR}/include"
    # Transitional: the Linux ATT channel and the platform diagnostics still sit
    # beside the vendor backend. They move to src/platform/<os>/ in the W and L
    # phases, and this entry goes away with them.
    "${PROJECT_SOURCE_DIR}/src/fallback")
target_link_libraries(OrbBle PRIVATE OrbBle::Session OrbBle::Protocol OrbBle::Platform)
if(ORBBLE_BACKEND STREQUAL "vendor")
    # Transitional: the C API still reads the vendor configuration / logging and
    # the Windows WinRT fallback, so it needs that include set and library. A
    # native product links none of it.
    target_link_libraries(OrbBle PRIVATE orbble_vendor_support)
endif()
if(_orb_library_type STREQUAL "SHARED")
    target_compile_definitions(OrbBle PRIVATE ORBBLE_BUILDING_DLL)
else()
    target_compile_definitions(OrbBle PUBLIC ORBBLE_STATIC)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(OrbBle PRIVATE "${PROJECT_SOURCE_DIR}/src/fallback/LinuxDirectGatt.cpp")
endif()
if(APPLE)
    target_sources(OrbBle PRIVATE "${PROJECT_SOURCE_DIR}/src/bindings/apple/OrbBleObjC.mm")
endif()
set_target_properties(OrbBle PROPERTIES OUTPUT_NAME OrbBle WINDOWS_EXPORT_ALL_SYMBOLS OFF)
orbble_configure_target(OrbBle)
install(TARGETS OrbBle RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY "${PROJECT_SOURCE_DIR}/include/" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    # Packaging merges all private static dependencies into the public archive.
    install(TARGETS orbble_session orbble_protocol orbble_platform
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    if(ORBBLE_BACKEND STREQUAL "vendor")
        install(TARGETS orbble_vendor ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    endif()
endif()

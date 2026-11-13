set(_orb_library_type SHARED)
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(_orb_library_type STATIC)
endif()
add_library(OrbBle ${_orb_library_type} OrbBleApi.cpp)
add_library(OrbBle::OrbBle ALIAS OrbBle)
target_include_directories(OrbBle PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_include_directories(OrbBle PRIVATE "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(OrbBle PRIVATE OrbBle::Session OrbBle::Protocol OrbBle::Platform)
if(_orb_library_type STREQUAL "SHARED")
    target_compile_definitions(OrbBle PRIVATE ORBBLE_BUILDING_DLL)
else()
    target_compile_definitions(OrbBle PUBLIC ORBBLE_STATIC)
endif()
if(APPLE)
    target_sources(OrbBle PRIVATE "${PROJECT_SOURCE_DIR}/src/bindings/apple/OrbBleObjC.mm")
endif()
if(ANDROID)
    target_include_directories(OrbBle PRIVATE "${PROJECT_SOURCE_DIR}/src/bindings/android")
    # The C API's JVM/bridge entry points live in the self-developed bridge
    # translation unit.
    target_link_libraries(OrbBle PRIVATE OrbBle::AndroidBridge)
endif()
set_target_properties(OrbBle PROPERTIES OUTPUT_NAME OrbBle WINDOWS_EXPORT_ALL_SYMBOLS OFF)
orbble_configure_target(OrbBle STANDARD ${ORBBLE_CXX_STANDARD})
install(TARGETS OrbBle RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY "${PROJECT_SOURCE_DIR}/include/" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    # Packaging merges all private static dependencies into the public archive.
    install(TARGETS orbble_session orbble_protocol orbble_platform
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
endif()
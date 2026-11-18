set(_omnible_library_type SHARED)
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(_omnible_library_type STATIC)
endif()
add_library(OmniBle ${_omnible_library_type} OmniBleApi.cpp)
add_library(OmniBle::OmniBle ALIAS OmniBle)
target_include_directories(OmniBle PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_include_directories(OmniBle PRIVATE "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(OmniBle PRIVATE OmniBle::Session OmniBle::Protocol OmniBle::Platform)
if(_omnible_library_type STREQUAL "SHARED")
    target_compile_definitions(OmniBle PRIVATE OMNIBLE_BUILDING_DLL)
else()
    target_compile_definitions(OmniBle PUBLIC OMNIBLE_STATIC)
endif()
if(ANDROID)
    target_include_directories(OmniBle PRIVATE "${PROJECT_SOURCE_DIR}/src/bindings/android")
    # The C API's JVM/bridge entry points live in the self-developed bridge
    # translation unit.
    target_link_libraries(OmniBle PRIVATE OmniBle::AndroidBridge)
endif()
set_target_properties(OmniBle PROPERTIES OUTPUT_NAME OmniBle WINDOWS_EXPORT_ALL_SYMBOLS OFF)
omnible_configure_target(OmniBle STANDARD ${OMNIBLE_CXX_STANDARD})
install(TARGETS OmniBle RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(FILES "${PROJECT_SOURCE_DIR}/include/OmniBle/omnible.h"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/OmniBle")
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    # Packaging merges all private static dependencies into the public archive.
    install(TARGETS omnible_session omnible_protocol omnible_platform
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
endif()

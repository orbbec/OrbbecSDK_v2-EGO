# Linux native backend. Self-developed code at ORBBLE_CXX_STANDARD (C++11).
# libdbus-1 is the control plane; the LE ATT data plane needs no extra library.
find_package(PkgConfig QUIET)
if(PKG_CONFIG_FOUND)
    pkg_check_modules(ORBBLE_DBUS QUIET IMPORTED_TARGET dbus-1)
endif()
if(NOT ORBBLE_DBUS_FOUND)
    find_path(ORBBLE_DBUS_INCLUDE_DIR dbus/dbus.h)
    find_library(ORBBLE_DBUS_LIBRARY NAMES dbus-1)
    if(NOT ORBBLE_DBUS_INCLUDE_DIR OR NOT ORBBLE_DBUS_LIBRARY)
        message(FATAL_ERROR
            "ORBBLE_BACKEND=native on Linux requires libdbus-1-dev "
            "(dbus/dbus.h and libdbus-1).")
    endif()
endif()

target_sources(orbble_platform PRIVATE
    AttChannel.cpp
    BluezBus.cpp
    BluezMessages.cpp
    LinuxBackend.cpp
    LinuxPeripheral.cpp
    LinuxSupport.cpp)
# PUBLIC, not PRIVATE: BluezMessages.h is a header of this target and includes
# <dbus/dbus.h>, so every consumer that includes it needs the D-Bus include
# directories too. The offline checks do exactly that.
if(TARGET PkgConfig::ORBBLE_DBUS)
    target_link_libraries(orbble_platform PUBLIC PkgConfig::ORBBLE_DBUS)
else()
    target_include_directories(orbble_platform PUBLIC ${ORBBLE_DBUS_INCLUDE_DIR})
    target_link_libraries(orbble_platform PUBLIC ${ORBBLE_DBUS_LIBRARY})
endif()
# Linux native backend. Self-developed code at OMNIBLE_CXX_STANDARD (C++11).
# libdbus-1 is the control plane; the LE ATT data plane needs no extra library.
find_package(PkgConfig QUIET)
if(PKG_CONFIG_FOUND)
    pkg_check_modules(OMNIBLE_DBUS QUIET IMPORTED_TARGET dbus-1)
endif()
if(NOT OMNIBLE_DBUS_FOUND)
    find_path(OMNIBLE_DBUS_INCLUDE_DIR dbus/dbus.h)
    find_library(OMNIBLE_DBUS_LIBRARY NAMES dbus-1)
    if(NOT OMNIBLE_DBUS_INCLUDE_DIR OR NOT OMNIBLE_DBUS_LIBRARY)
        message(FATAL_ERROR
            "OMNIBLE_BACKEND=native on Linux requires libdbus-1-dev "
            "(dbus/dbus.h and libdbus-1).")
    endif()
endif()

target_sources(omnible_platform PRIVATE
    AttChannel.cpp
    BluezBus.cpp
    BluezMessages.cpp
    LinuxBackend.cpp
    LinuxPeripheral.cpp
    LinuxSupport.cpp)
# PUBLIC, not PRIVATE: BluezMessages.h is a header of this target and includes
# <dbus/dbus.h>, so every consumer that includes it needs the D-Bus include
# directories too.
if(TARGET PkgConfig::OMNIBLE_DBUS)
    target_link_libraries(omnible_platform PUBLIC PkgConfig::OMNIBLE_DBUS)
else()
    target_include_directories(omnible_platform PUBLIC ${OMNIBLE_DBUS_INCLUDE_DIR})
    target_link_libraries(omnible_platform PUBLIC ${OMNIBLE_DBUS_LIBRARY})
endif()

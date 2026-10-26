# Attempt to load DBus1 as CONFIG silently.
# Cross sysroots may ship a DBus1Config that resolves to libdbus-1.a, which
# cannot be linked into shared libraries unless it was built with -fPIC.
if(NOT DBus1_NO_CONFIG)
    find_package(DBus1 CONFIG QUIET)
endif()

if(TARGET DBus1::DBus1)
    set(DBus1_LIBRARIES DBus1::DBus1)
    set(DBus1_FOUND TRUE)
elseif(TARGET dbus-1)
    add_library(DBus1::DBus1 INTERFACE IMPORTED)
    target_link_libraries(DBus1::DBus1 INTERFACE dbus-1)
    set(DBus1_LIBRARIES DBus1::DBus1)
    set(DBus1_FOUND TRUE)
elseif(DBus1_LIBRARY AND EXISTS "${DBus1_LIBRARY}")
    set(DBus1_INCLUDE_DIRS "")
    if(DBus1_INCLUDE_DIR AND IS_DIRECTORY "${DBus1_INCLUDE_DIR}")
        list(APPEND DBus1_INCLUDE_DIRS "${DBus1_INCLUDE_DIR}")
    endif()
    if(DBus1_ARCH_INCLUDE_DIR AND IS_DIRECTORY "${DBus1_ARCH_INCLUDE_DIR}")
        list(APPEND DBus1_INCLUDE_DIRS "${DBus1_ARCH_INCLUDE_DIR}")
    endif()

    add_library(DBus1::DBus1 UNKNOWN IMPORTED)
    set_target_properties(DBus1::DBus1 PROPERTIES
        IMPORTED_LOCATION "${DBus1_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${DBus1_INCLUDE_DIRS}")
    set(DBus1_LIBRARIES DBus1::DBus1)
    set(DBus1_FOUND TRUE)
endif()

# If DBus1 was not found, try to find it through pkg-config.
if(NOT TARGET DBus1::DBus1)
    find_package(PkgConfig REQUIRED)

    if(NOT TARGET PkgConfig::DBus1)
        pkg_check_modules(DBus1 REQUIRED IMPORTED_TARGET dbus-1)
    endif()

    if(NOT TARGET dbus-1)
        add_library(dbus-1 INTERFACE IMPORTED)
        target_link_libraries(dbus-1 INTERFACE PkgConfig::DBus1)
    endif()

    add_library(DBus1::DBus1 INTERFACE IMPORTED)
    target_link_libraries(DBus1::DBus1 INTERFACE PkgConfig::DBus1)
    set(DBus1_LIBRARIES DBus1::DBus1)
    set(DBus1_FOUND TRUE)
endif()

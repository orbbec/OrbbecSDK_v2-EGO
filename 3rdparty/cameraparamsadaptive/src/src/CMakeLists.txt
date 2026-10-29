# Copyright (c) Orbbec Inc. All Rights Reserved.
# Licensed under the MIT License.

cmake_minimum_required(VERSION 3.10)

add_library(camadapt STATIC)

target_include_directories(camadapt
    PUBLIC
        "$<BUILD_INTERFACE:${CAMPARAMS_PUBLIC_HEADERS_DIR}>"
        "$<INSTALL_INTERFACE:include>"
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
        ${CAMPARAMS_3RDPARTY_DIR}
)

target_sources(camadapt PRIVATE
    FileIo.cpp
    ImageTransform.cpp
    ParamTransform.cpp
    ConvertJsonGen.cpp
    ConvertJsonValidate.cpp
    YamlSerialization.cpp
    CamParamsAPI.cpp
)

# Install + export rules only when this repository is the top-level project (i.e. a consumer
# built camadapt standalone), not when it is embedded with add_subdirectory().
# Everything generated here is written into the build tree, so the published subset
# (CMakeLists.txt + 3rdparty + configs + include + src) stays self-contained.
get_filename_component(CAMPARAMS_ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
if(CMAKE_SOURCE_DIR STREQUAL CAMPARAMS_ROOT_DIR)
    include(GNUInstallDirs)
    include(CMakePackageConfigHelpers)

    install(TARGETS camadapt EXPORT camadaptTargets
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
            LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(DIRECTORY ${CAMPARAMS_PUBLIC_HEADERS_DIR}/camadapt
            DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

    set(CAMPARAMS_CMAKE_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/camadapt)
    install(EXPORT camadaptTargets
            FILE camadaptTargets.cmake
            NAMESPACE camadapt::
            DESTINATION ${CAMPARAMS_CMAKE_DIR})

    # Package config written into the build tree (no extra source file to keep track of).
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/camadaptConfig.cmake"
         "include(\"\${CMAKE_CURRENT_LIST_DIR}/camadaptTargets.cmake\")\n")
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/camadaptConfigVersion.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/camadaptConfig.cmake"
                  "${CMAKE_CURRENT_BINARY_DIR}/camadaptConfigVersion.cmake"
            DESTINATION ${CAMPARAMS_CMAKE_DIR})
endif()
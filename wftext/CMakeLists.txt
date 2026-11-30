cmake_minimum_required(VERSION 3.20)
project(KMwaterfalltext VERSION 1.0.0 LANGUAGES CXX)

include(CMakePackageConfigHelpers)
include(GenerateExportHeader)
include(GNUInstallDirs)
find_package(Threads REQUIRED)

# Reuse the lwkit loopback socket implementation, without linking the SSTV modem.
set(LWKIT_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." CACHE PATH "lwkit source directory")
add_library(KMwaterfalltext SHARED
    src/KMwaterfalltext.cpp
    src/waterfall_pcm.cpp
    "${LWKIT_SOURCE_DIR}/sstv/src/udp.cpp"
)
add_library(KMwaterfalltext::KMwaterfalltext ALIAS KMwaterfalltext)
target_compile_features(KMwaterfalltext PUBLIC cxx_std_17)
set_target_properties(KMwaterfalltext PROPERTIES
    VERSION "${PROJECT_VERSION}"
    SOVERSION "${PROJECT_VERSION_MAJOR}"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    CXX_EXTENSIONS OFF
)
generate_export_header(KMwaterfalltext
    EXPORT_FILE_NAME "${CMAKE_CURRENT_BINARY_DIR}/include/KMwaterfalltext/export.hpp")
target_include_directories(KMwaterfalltext PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
    PRIVATE
    "${LWKIT_SOURCE_DIR}/audio/include"
    "${LWKIT_SOURCE_DIR}/common/include"
    "${LWKIT_SOURCE_DIR}/sstv/src"
)
target_link_libraries(KMwaterfalltext PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(KMwaterfalltext PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(KMwaterfalltext PRIVATE ws2_32)
endif()

install(TARGETS KMwaterfalltext EXPORT KMwaterfalltextTargets
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(FILES include/KMwaterfalltext/KMwaterfalltext.hpp
    include/KMwaterfalltext/WaterfallTextProtocol.hpp
    "${CMAKE_CURRENT_BINARY_DIR}/include/KMwaterfalltext/export.hpp"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/KMwaterfalltext")
set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/KMwaterfalltext")
install(EXPORT KMwaterfalltextTargets NAMESPACE KMwaterfalltext:: DESTINATION "${package_dir}")
configure_package_config_file(cmake/KMwaterfalltextConfig.cmake.in KMwaterfalltextConfig.cmake
    INSTALL_DESTINATION "${package_dir}")
write_basic_package_version_file(KMwaterfalltextConfigVersion.cmake COMPATIBILITY SameMajorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/KMwaterfalltextConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/KMwaterfalltextConfigVersion.cmake"
    DESTINATION "${package_dir}")
install(FILES README.md LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/KMwaterfalltext")

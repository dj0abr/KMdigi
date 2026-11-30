cmake_minimum_required(VERSION 3.20)
project(KMpskbake VERSION 1.0.0 LANGUAGES C CXX)

include(CMakePackageConfigHelpers)
include(GenerateExportHeader)
include(GNUInstallDirs)
find_package(Threads REQUIRED)

# Use lwkit's existing loopback socket and pinned LiquidDSP build.
set(LWKIT_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." CACHE PATH "lwkit source directory")
if(NOT TARGET liquid::liquid-static)
    include("${LWKIT_SOURCE_DIR}/sstv/cmake/LiquidDSP.cmake")
    if(MINGW AND TARGET core AND NOT KMSSTV_LIQUID_BUILD_DIR)
        target_include_directories(core PRIVATE "${LWKIT_SOURCE_DIR}/sstv/cmake/mingw-compat")
    endif()
endif()

add_library(KMpskbake SHARED
    src/KMpskbake.cpp
    third_party/qo100-psk/beacon_dsp.cpp
    third_party/qo100-psk/beacon_fec.cpp
    "${LWKIT_SOURCE_DIR}/sstv/src/udp.cpp"
)
add_library(KMpskbake::KMpskbake ALIAS KMpskbake)
target_compile_features(KMpskbake PUBLIC cxx_std_17)
set_target_properties(KMpskbake PROPERTIES
    VERSION "${PROJECT_VERSION}"
    SOVERSION "${PROJECT_VERSION_MAJOR}"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    CXX_EXTENSIONS OFF
)
generate_export_header(KMpskbake
    EXPORT_FILE_NAME "${CMAKE_CURRENT_BINARY_DIR}/include/KMpskbake/export.hpp")
target_include_directories(KMpskbake PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
    PRIVATE
    third_party/qo100-psk
    "${LWKIT_SOURCE_DIR}/audio/include"
    "${LWKIT_SOURCE_DIR}/common/include"
    "${LWKIT_SOURCE_DIR}/sstv/src"
)
target_link_libraries(KMpskbake PRIVATE Threads::Threads liquid::liquid-static)
if(WIN32)
    target_compile_definitions(KMpskbake PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(KMpskbake PRIVATE ws2_32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(KMpskbake PRIVATE m)
    target_link_options(KMpskbake PRIVATE "LINKER:--exclude-libs,ALL")
endif()

install(TARGETS KMpskbake EXPORT KMpskbakeTargets
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(FILES include/KMpskbake/KMpskbake.hpp include/KMpskbake/PskBakeProtocol.hpp
    "${CMAKE_CURRENT_BINARY_DIR}/include/KMpskbake/export.hpp"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/KMpskbake")
set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/KMpskbake")
install(EXPORT KMpskbakeTargets NAMESPACE KMpskbake:: DESTINATION "${package_dir}")
configure_package_config_file(cmake/KMpskbakeConfig.cmake.in KMpskbakeConfig.cmake
    INSTALL_DESTINATION "${package_dir}")
write_basic_package_version_file(KMpskbakeConfigVersion.cmake COMPATIBILITY SameMajorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/KMpskbakeConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/KMpskbakeConfigVersion.cmake"
    DESTINATION "${package_dir}")
install(FILES README.md DESTINATION "${CMAKE_INSTALL_DATADIR}/KMpskbake")
install(FILES third_party/qo100-psk/COPYING third_party/qo100-psk/ORIGIN.md
    DESTINATION "${CMAKE_INSTALL_DATADIR}/KMpskbake/licenses")
if(liquid_license)
    install(FILES "${liquid_license}" DESTINATION "${CMAKE_INSTALL_DATADIR}/KMpskbake/licenses"
        RENAME LiquidDSP.txt)
endif()

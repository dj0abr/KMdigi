cmake_minimum_required(VERSION 3.20)
project(KMmmbake VERSION 1.1.0 LANGUAGES C CXX)

include(CMakePackageConfigHelpers)
include(GenerateExportHeader)
include(GNUInstallDirs)
find_package(Threads REQUIRED)
find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Core)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Core)
find_package(ZLIB REQUIRED)
find_package(LibXml2 REQUIRED)

set(LWKIT_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." CACHE PATH "lwkit source directory")
set(hsmodem_dir "${LWKIT_SOURCE_DIR}/hsmodem")
if(NOT TARGET liquid::liquid-static)
    include("${LWKIT_SOURCE_DIR}/sstv/cmake/LiquidDSP.cmake")
    if(MINGW AND TARGET core AND NOT KMSSTV_LIQUID_BUILD_DIR)
        target_include_directories(core PRIVATE "${LWKIT_SOURCE_DIR}/sstv/cmake/mingw-compat")
    endif()
endif()

add_library(KMmmbake SHARED
    src/KMmmbake.cpp
    src/beacon_messages.cpp
    src/beacon_text.cpp
    src/bulletin.cpp
    src/bulletin_zip.cpp
    src/frame_decoder.cpp
    src/receiver.cpp
    "${LWKIT_SOURCE_DIR}/sstv/src/udp.cpp"
    "${hsmodem_dir}/src/pilot_afc.cpp"
    "${hsmodem_dir}/third_party/hsmodem/fec.cpp"
    "${hsmodem_dir}/third_party/hsmodem/symboltracker.cpp")
add_library(KMmmbake::KMmmbake ALIAS KMmmbake)
target_compile_features(KMmmbake PUBLIC cxx_std_17)
set_target_properties(KMmmbake PROPERTIES
    VERSION "${PROJECT_VERSION}" SOVERSION "${PROJECT_VERSION_MAJOR}"
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON CXX_EXTENSIONS OFF)
generate_export_header(KMmmbake
    EXPORT_FILE_NAME "${CMAKE_CURRENT_BINARY_DIR}/include/KMmmbake/export.hpp")
target_include_directories(KMmmbake PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
    PRIVATE
    "${LWKIT_SOURCE_DIR}/audio/include"
    "${LWKIT_SOURCE_DIR}/common/include"
    "${LWKIT_SOURCE_DIR}/sstv/src"
    "${hsmodem_dir}/src"
    "${hsmodem_dir}/third_party/hsmodem")
target_link_libraries(KMmmbake PRIVATE Threads::Threads liquid::liquid-static
    Qt${QT_VERSION_MAJOR}::Core ZLIB::ZLIB LibXml2::LibXml2)
if(WIN32)
    target_compile_definitions(KMmmbake PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _USE_MATH_DEFINES)
    target_link_libraries(KMmmbake PRIVATE ws2_32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(KMmmbake PRIVATE m)
    target_link_options(KMmmbake PRIVATE "LINKER:--exclude-libs,ALL")
endif()

install(TARGETS KMmmbake EXPORT KMmmbakeTargets
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(FILES include/KMmmbake/KMmmbake.hpp include/KMmmbake/MmBakeProtocol.hpp
    "${CMAKE_CURRENT_BINARY_DIR}/include/KMmmbake/export.hpp"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/KMmmbake")
set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/KMmmbake")
install(EXPORT KMmmbakeTargets NAMESPACE KMmmbake:: DESTINATION "${package_dir}")
configure_package_config_file(cmake/KMmmbakeConfig.cmake.in KMmmbakeConfig.cmake
    INSTALL_DESTINATION "${package_dir}")
write_basic_package_version_file(KMmmbakeConfigVersion.cmake COMPATIBILITY SameMajorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/KMmmbakeConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/KMmmbakeConfigVersion.cmake" DESTINATION "${package_dir}")
install(FILES README.md DESTINATION "${CMAKE_INSTALL_DATADIR}/KMmmbake")
install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/KMmmbake/licenses"
    RENAME GPL-3.0.txt)
if(liquid_license)
    install(FILES "${liquid_license}" DESTINATION "${CMAKE_INSTALL_DATADIR}/KMmmbake/licenses"
        RENAME LiquidDSP.txt)
endif()

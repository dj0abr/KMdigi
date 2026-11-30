cmake_minimum_required(VERSION 3.20)
project(KMkgstv VERSION 1.4.0 LANGUAGES C CXX)

find_path(LWKIT_PROTOCOL_INCLUDE_DIR lwkit/ModuleEvent.hpp
    HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../common/include" REQUIRED)

include(CMakePackageConfigHelpers)
include(GenerateExportHeader)
include(GNUInstallDirs)
include(CTest)
include(cmake/LiquidDSP.cmake)
find_package(Threads REQUIRED)

option(KMKGSTV_BUILD_GUI "Build the Qt sound-card and image test application" OFF)
option(KMKGSTV_BUILD_ENCODER "Enable transmission and build the image-to-WAV tool" ON)

add_library(KMkgstv SHARED src/KMkgstv.cpp src/image_packet.cpp src/protocol.cpp
    src/receiver.cpp src/tile.cpp src/udp.cpp)
add_library(KMkgstv::KMkgstv ALIAS KMkgstv)
target_compile_features(KMkgstv PUBLIC cxx_std_17)
target_include_directories(KMkgstv PRIVATE "${LWKIT_PROTOCOL_INCLUDE_DIR}")
target_link_libraries(KMkgstv PRIVATE kmkgstv_liquid Threads::Threads)
set_target_properties(KMkgstv PROPERTIES
    VERSION "${PROJECT_VERSION}" SOVERSION "${PROJECT_VERSION_MAJOR}"
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON CXX_EXTENSIONS OFF)
if(WIN32)
    set_target_properties(KMkgstv PROPERTIES PREFIX "lib")
    target_compile_definitions(KMkgstv PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(KMkgstv PRIVATE ws2_32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND
       CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_link_options(KMkgstv PRIVATE "LINKER:--exclude-libs,ALL")
endif()

generate_export_header(KMkgstv EXPORT_FILE_NAME "${CMAKE_CURRENT_BINARY_DIR}/include/KMkgstv/export.hpp")
target_include_directories(KMkgstv PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")

if(KMKGSTV_BUILD_ENCODER)
    set(stb_dir "${CMAKE_CURRENT_SOURCE_DIR}/../sstv/third_party/stb")
    if(NOT EXISTS "${stb_dir}/stb_image.h")
        message(FATAL_ERROR "The encoder reuses stb_image from ../sstv. Use KMKGSTV_BUILD_ENCODER=OFF for an RX-only build.")
    endif()
    set(encoder_sources src/transmitter.cpp src/tx_image.cpp)
    target_sources(KMkgstv PRIVATE ${encoder_sources})
    target_compile_definitions(KMkgstv PRIVATE KMKGSTV_HAS_TX)
    target_include_directories(KMkgstv SYSTEM PRIVATE "${stb_dir}")

    add_executable(kmkgstv-encode tools/encode_image.cpp
        ${encoder_sources} src/protocol.cpp src/tile.cpp)
    target_compile_features(kmkgstv-encode PRIVATE cxx_std_17)
    target_include_directories(kmkgstv-encode PRIVATE src include "${CMAKE_CURRENT_BINARY_DIR}/include")
    target_include_directories(kmkgstv-encode SYSTEM PRIVATE "${stb_dir}")
    set_target_properties(kmkgstv-encode PROPERTIES CXX_EXTENSIONS OFF)
    if(WIN32)
        target_compile_definitions(kmkgstv-encode PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    endif()
    install(TARGETS kmkgstv-encode RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    install(FILES "${stb_dir}/LICENSE" DESTINATION "${CMAKE_INSTALL_DATADIR}/KMkgstv/licenses"
        RENAME stb.txt)
endif()

if(KMKGSTV_BUILD_GUI)
    find_package(KMaudio 1 CONFIG REQUIRED)
    find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets Network)
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Network)
    add_executable(kmkgstv-test WIN32 gui/main.cpp gui/audio_waterfall.cpp)
    target_link_libraries(kmkgstv-test PRIVATE KMkgstv::KMkgstv KMaudio::KMaudio kmkgstv_liquid
        Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network)
    if(WIN32)
        add_custom_command(TARGET kmkgstv-test POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:KMaudio::KMaudio>" "$<TARGET_FILE_DIR:kmkgstv-test>"
            VERBATIM)
        install(FILES "$<TARGET_FILE:KMaudio::KMaudio>" DESTINATION "${CMAKE_INSTALL_BINDIR}")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set_target_properties(kmkgstv-test PROPERTIES
            INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}"
            INSTALL_RPATH_USE_LINK_PATH ON)
    endif()
    install(TARGETS kmkgstv-test RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

if(BUILD_TESTING)
    add_executable(kmkgstv-udp-test tests/udp_loopback.cpp src/udp.cpp)
    target_include_directories(kmkgstv-udp-test PRIVATE src)
    target_link_libraries(kmkgstv-udp-test PRIVATE KMkgstv::KMkgstv Threads::Threads)
    if(WIN32)
        target_compile_definitions(kmkgstv-udp-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(kmkgstv-udp-test PRIVATE ws2_32)
    endif()
    add_test(NAME kmkgstv.udp-lifecycle COMMAND kmkgstv-udp-test)
    set_tests_properties(kmkgstv.udp-lifecycle PROPERTIES TIMEOUT 10)
endif()

install(TARGETS KMkgstv EXPORT KMkgstvTargets
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(FILES include/KMkgstv/KMkgstv.hpp include/KMkgstv/UdpImage.hpp
    include/KMkgstv/KgstvProtocol.hpp include/KMkgstv/ImagePacket.hpp
    "${CMAKE_CURRENT_BINARY_DIR}/include/KMkgstv/export.hpp"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/KMkgstv")

set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/KMkgstv")
install(EXPORT KMkgstvTargets NAMESPACE KMkgstv:: DESTINATION "${package_dir}")
configure_package_config_file(cmake/KMkgstvConfig.cmake.in KMkgstvConfig.cmake
    INSTALL_DESTINATION "${package_dir}")
write_basic_package_version_file(KMkgstvConfigVersion.cmake COMPATIBILITY SameMajorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/KMkgstvConfig.cmake"
              "${CMAKE_CURRENT_BINARY_DIR}/KMkgstvConfigVersion.cmake"
    DESTINATION "${package_dir}")

install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/KMkgstv/licenses" RENAME MIT.txt)
if(liquid_license)
    install(FILES "${liquid_license}" DESTINATION "${CMAKE_INSTALL_DATADIR}/KMkgstv/licenses"
        RENAME LiquidDSP.txt)
endif()
install(FILES README.md DESTINATION "${CMAKE_INSTALL_DATADIR}/KMkgstv")

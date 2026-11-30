cmake_minimum_required(VERSION 3.20)
project(KMsstv VERSION 1.3.0 LANGUAGES C CXX)

find_path(LWKIT_PROTOCOL_INCLUDE_DIR lwkit/ModuleEvent.hpp
    HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../common/include" REQUIRED)

include(CMakePackageConfigHelpers)
include(GenerateExportHeader)
include(GNUInstallDirs)
include(CTest)
include(cmake/LiquidDSP.cmake)

option(KMSSTV_BUILD_GUI "Build the Qt test program with KMaudio" OFF)
find_package(Threads REQUIRED)

add_library(kmsstv_codec STATIC src/core/encoder.cpp src/core/decoder.cpp)
target_compile_features(kmsstv_codec PUBLIC cxx_std_17)
target_link_libraries(kmsstv_codec PRIVATE liquid::liquid-static)
set_target_properties(kmsstv_codec PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    CXX_EXTENSIONS OFF
)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(kmsstv_codec PRIVATE m)
endif()

add_library(KMsstv SHARED src/KMsstv.cpp src/image_file.cpp src/image_packet.cpp src/udp.cpp)
add_library(KMsstv::KMsstv ALIAS KMsstv)
target_include_directories(KMsstv PRIVATE "${LWKIT_PROTOCOL_INCLUDE_DIR}")
target_compile_features(KMsstv PUBLIC cxx_std_17)
target_link_libraries(KMsstv PRIVATE kmsstv_codec Threads::Threads)
target_include_directories(KMsstv SYSTEM PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb")
set_target_properties(KMsstv PROPERTIES
    VERSION "${PROJECT_VERSION}"
    SOVERSION "${PROJECT_VERSION_MAJOR}"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    CXX_EXTENSIONS OFF
)
generate_export_header(KMsstv EXPORT_FILE_NAME "${CMAKE_CURRENT_BINARY_DIR}/include/KMsstv/export.hpp")
target_include_directories(KMsstv PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
)
if(WIN32)
    target_compile_definitions(KMsstv PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(KMsstv PRIVATE ws2_32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(KMsstv PRIVATE "LINKER:--exclude-libs,ALL")
endif()

if(KMSSTV_BUILD_GUI)
    find_package(KMaudio 1 CONFIG REQUIRED)
    find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets Network)
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Network)
    add_executable(kmsstv-test WIN32 gui/main.cpp)
    target_link_libraries(kmsstv-test PRIVATE KMsstv::KMsstv KMaudio::KMaudio
        Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network)
    if(WIN32)
        add_custom_command(TARGET kmsstv-test POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:KMaudio::KMaudio>" "$<TARGET_FILE_DIR:kmsstv-test>"
            VERBATIM)
        install(FILES "$<TARGET_FILE:KMaudio::KMaudio>" DESTINATION "${CMAKE_INSTALL_BINDIR}")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set_target_properties(kmsstv-test PROPERTIES
            INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}"
            INSTALL_RPATH_USE_LINK_PATH ON)
    endif()
    install(TARGETS kmsstv-test RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

if(BUILD_TESTING)
    add_executable(kmsstv-codec-test tests/codec_reference.cpp)
    target_include_directories(kmsstv-codec-test PRIVATE src)
    target_link_libraries(kmsstv-codec-test PRIVATE kmsstv_codec Threads::Threads)
    add_test(NAME kmsstv.codec-reference COMMAND kmsstv-codec-test)

    add_executable(kmsstv-fast-codec-test tests/codec_fast_reference.cpp)
    target_include_directories(kmsstv-fast-codec-test PRIVATE src)
    target_link_libraries(kmsstv-fast-codec-test PRIVATE kmsstv_codec)
    add_test(NAME kmsstv.fast-codec-reference COMMAND kmsstv-fast-codec-test)

    add_executable(kmsstv-udp-test tests/udp_loopback.cpp src/udp.cpp)
    target_include_directories(kmsstv-udp-test PRIVATE src)
    target_link_libraries(kmsstv-udp-test PRIVATE KMsstv::KMsstv kmsstv_codec Threads::Threads)
    if(WIN32)
        target_compile_definitions(kmsstv-udp-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(kmsstv-udp-test PRIVATE ws2_32)
    endif()
    add_test(NAME kmsstv.udp-loopback COMMAND kmsstv-udp-test)
    set_tests_properties(kmsstv.codec-reference kmsstv.fast-codec-reference
                         kmsstv.udp-loopback PROPERTIES TIMEOUT 60)
endif()

install(TARGETS KMsstv EXPORT KMsstvTargets
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(FILES include/KMsstv/KMsstv.hpp include/KMsstv/UdpImage.hpp
    include/KMsstv/SstvProtocol.hpp include/KMsstv/ImagePacket.hpp
    "${CMAKE_CURRENT_BINARY_DIR}/include/KMsstv/export.hpp"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/KMsstv")

set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/KMsstv")
install(EXPORT KMsstvTargets NAMESPACE KMsstv:: DESTINATION "${package_dir}")
configure_package_config_file(cmake/KMsstvConfig.cmake.in KMsstvConfig.cmake
    INSTALL_DESTINATION "${package_dir}")
write_basic_package_version_file(KMsstvConfigVersion.cmake COMPATIBILITY SameMajorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/KMsstvConfig.cmake"
              "${CMAKE_CURRENT_BINARY_DIR}/KMsstvConfigVersion.cmake"
    DESTINATION "${package_dir}")
install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/KMsstv/licenses" RENAME GPL-3.0.txt)
install(FILES "${liquid_license}" DESTINATION "${CMAKE_INSTALL_DATADIR}/KMsstv/licenses" RENAME LiquidDSP.txt)
install(FILES third_party/stb/LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/KMsstv/licenses" RENAME stb.txt)
install(FILES README.md DESTINATION "${CMAKE_INSTALL_DATADIR}/KMsstv")

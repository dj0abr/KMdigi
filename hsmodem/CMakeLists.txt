cmake_minimum_required(VERSION 3.20)
project(KMhsmodem VERSION 1.4.0 LANGUAGES C CXX)

include(CMakePackageConfigHelpers)
include(GenerateExportHeader)
include(GNUInstallDirs)
include(CTest)
find_package(Threads REQUIRED)
find_path(LWKIT_PROTOCOL_INCLUDE_DIR lwkit/ModuleEvent.hpp
    HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../common/include" REQUIRED)
include(cmake/LiquidDSP.cmake)

add_library(KMhsmodem SHARED
    src/KMhsmodem.cpp
    src/image_assembler.cpp
    src/image_audio.cpp
    src/pilot_afc.cpp
    src/protocol.cpp
    src/receiver.cpp
    src/tx_modulator.cpp
    src/udp.cpp
    third_party/hsmodem/fec.cpp
    third_party/hsmodem/symboltracker.cpp)
add_library(KMhsmodem::KMhsmodem ALIAS KMhsmodem)
target_compile_features(KMhsmodem PUBLIC cxx_std_17)
target_include_directories(KMhsmodem PRIVATE
    "${LWKIT_PROTOCOL_INCLUDE_DIR}" third_party/hsmodem)
target_link_libraries(KMhsmodem PRIVATE kmhsmodem_liquid Threads::Threads)
set_target_properties(KMhsmodem PROPERTIES
    VERSION "${PROJECT_VERSION}" SOVERSION "${PROJECT_VERSION_MAJOR}"
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON CXX_EXTENSIONS OFF)
if(WIN32)
    set_target_properties(KMhsmodem PROPERTIES PREFIX "lib")
    target_compile_definitions(KMhsmodem PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _USE_MATH_DEFINES)
    target_link_libraries(KMhsmodem PRIVATE ws2_32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_link_options(KMhsmodem PRIVATE "LINKER:--exclude-libs,ALL")
endif()

generate_export_header(KMhsmodem EXPORT_FILE_NAME "${CMAKE_CURRENT_BINARY_DIR}/include/KMhsmodem/export.hpp")
target_include_directories(KMhsmodem PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")

if(BUILD_TESTING)
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_executable(kmhsmodem-test-host tests/udp_host.cpp)
        target_link_libraries(kmhsmodem-test-host PRIVATE KMhsmodem::KMhsmodem)
        add_test(NAME kmhsmodem.udp-loopback
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/udp_loopback.py"
                    "$<TARGET_FILE:kmhsmodem-test-host>")
        set_tests_properties(kmhsmodem.udp-loopback PROPERTIES TIMEOUT 70 RUN_SERIAL TRUE)
    endif()
endif()

install(TARGETS KMhsmodem EXPORT KMhsmodemTargets
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(FILES include/KMhsmodem/KMhsmodem.hpp include/KMhsmodem/HsmodemProtocol.hpp
    include/KMhsmodem/ImagePacket.hpp "${CMAKE_CURRENT_BINARY_DIR}/include/KMhsmodem/export.hpp"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/KMhsmodem")

set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/KMhsmodem")
install(EXPORT KMhsmodemTargets NAMESPACE KMhsmodem:: DESTINATION "${package_dir}")
configure_package_config_file(cmake/KMhsmodemConfig.cmake.in KMhsmodemConfig.cmake
    INSTALL_DESTINATION "${package_dir}")
write_basic_package_version_file(KMhsmodemConfigVersion.cmake COMPATIBILITY SameMajorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/KMhsmodemConfig.cmake"
              "${CMAKE_CURRENT_BINARY_DIR}/KMhsmodemConfigVersion.cmake"
    DESTINATION "${package_dir}")

install(FILES README.md DESTINATION "${CMAKE_INSTALL_DATADIR}/KMhsmodem")
install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/KMhsmodem/licenses" RENAME GPL-3.0.txt)
install(FILES third_party/LICENSE-KG-STV
    DESTINATION "${CMAKE_INSTALL_DATADIR}/KMhsmodem/licenses" RENAME KG-STV-MIT.txt)
install(FILES "${liquid_license}" DESTINATION "${CMAKE_INSTALL_DATADIR}/KMhsmodem/licenses"
    RENAME LiquidDSP.txt)

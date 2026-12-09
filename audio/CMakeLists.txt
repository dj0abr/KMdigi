cmake_minimum_required(VERSION 3.20)
project(KMaudio VERSION 1.9.0 LANGUAGES C CXX)

find_path(LWKIT_PROTOCOL_INCLUDE_DIR lwkit/ModuleEvent.hpp
    HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../common/include" REQUIRED)

include(CMakePackageConfigHelpers)
include(CTest)
include(FetchContent)
include(GenerateExportHeader)
include(GNUInstallDirs)

option(KMAUDIO_BUILD_GUI "Build the Qt loopback program" ON)
set(KMAUDIO_LIQUID_REF "origin/master" CACHE STRING "LiquidDSP Git branch, tag or commit")

# Use LiquidDSP from GitHub. Keep it inside the KMaudio shared library.
FetchContent_Declare(kmaudio_liquid
    GIT_REPOSITORY https://github.com/jgaeddert/liquid-dsp.git
    GIT_TAG "${KMAUDIO_LIQUID_REF}"
    SOURCE_SUBDIR kmaudio-source-only
)
FetchContent_Declare(kmaudio_miniaudio
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG 877ea4a7c2601c7b0f2a44e83dfac42e6470fea6 # 0.11.26
    SOURCE_SUBDIR kmaudio-source-only
)
FetchContent_MakeAvailable(kmaudio_liquid kmaudio_miniaudio)

function(add_kmaudio_liquid)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build shared LiquidDSP" FORCE)
    set(BUILD_STATIC_LIBS ON CACHE BOOL "Build static LiquidDSP" FORCE)
    foreach(option BUILD_EXAMPLES BUILD_AUTOTESTS BUILD_BENCHMARKS BUILD_SANDBOX
                   BUILD_DOC ENABLE_SIMD FIND_THREADS FIND_FFTW ENABLE_LOGGING)
        set(${option} OFF CACHE BOOL "Disabled for KMaudio's LiquidDSP build" FORCE)
    endforeach()
    add_subdirectory("${kmaudio_liquid_SOURCE_DIR}" "${kmaudio_liquid_BINARY_DIR}" EXCLUDE_FROM_ALL)
    if(MINGW)
        if(TARGET core)
            target_include_directories(core PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/mingw-compat")
        endif()
        # The MinGW compiler driver already links the C runtime and its math functions.
        foreach(property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
            get_target_property(dependencies liquid-static ${property})
            if(dependencies)
                list(REMOVE_ITEM dependencies c m)
                set_property(TARGET liquid-static PROPERTY ${property} "${dependencies}")
            endif()
        endforeach()
    endif()
endfunction()
add_kmaudio_liquid()

find_package(Threads REQUIRED)

add_library(KMaudio SHARED
    src/KMaudio.cpp
    src/audio_device.cpp
    src/sample_queue.cpp
    src/scheduled_output.cpp
    src/spectrum.cpp
    src/spectrum_datagram.cpp
    src/udp.cpp
    src/wave_file.cpp
    "${kmaudio_miniaudio_SOURCE_DIR}/miniaudio.c"
)
add_library(KMaudio::KMaudio ALIAS KMaudio)
target_include_directories(KMaudio PRIVATE "${LWKIT_PROTOCOL_INCLUDE_DIR}")
target_compile_features(KMaudio PUBLIC cxx_std_17)
set_target_properties(KMaudio PROPERTIES
    VERSION "${PROJECT_VERSION}"
    SOVERSION "${PROJECT_VERSION_MAJOR}"
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    CXX_EXTENSIONS OFF
)
generate_export_header(KMaudio EXPORT_FILE_NAME "${CMAKE_CURRENT_BINARY_DIR}/include/KMaudio/export.hpp")
target_include_directories(KMaudio
    PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
    PRIVATE
        "${kmaudio_miniaudio_SOURCE_DIR}"
)
target_compile_definitions(KMaudio PRIVATE MA_NO_NULL MA_NO_DECODING MA_NO_ENCODING MA_NO_ENGINE)
target_link_libraries(KMaudio PRIVATE Threads::Threads liquid::liquid-static ${CMAKE_DL_LIBS})
if(WIN32)
    target_compile_definitions(KMaudio PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_sources(KMaudio PRIVATE src/capture_gain_windows.cpp)
    target_link_libraries(KMaudio PRIVATE ws2_32 ole32 uuid)
else()
    target_sources(KMaudio PRIVATE src/capture_gain_pulse.cpp)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(PULSE QUIET IMPORTED_TARGET libpulse)
    endif()
    if(TARGET PkgConfig::PULSE)
        target_compile_definitions(KMaudio PRIVATE KMAUDIO_HAS_LIBPULSE)
        target_link_libraries(KMaudio PRIVATE PkgConfig::PULSE)
    endif()
    target_link_options(KMaudio PRIVATE "LINKER:--exclude-libs,ALL")
endif()

add_library(KMaudioProtocol INTERFACE)
set_target_properties(KMaudioProtocol PROPERTIES EXPORT_NAME Protocol)
target_compile_features(KMaudioProtocol INTERFACE cxx_std_17)
target_include_directories(KMaudioProtocol INTERFACE
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")

if(KMAUDIO_BUILD_GUI)
    find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets Network)
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Network)
    add_executable(kmaudio-loopback WIN32 gui/main.cpp)
    target_link_libraries(kmaudio-loopback PRIVATE KMaudio::KMaudio
        Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set_target_properties(kmaudio-loopback PROPERTIES
            INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
    endif()
    install(TARGETS kmaudio-loopback RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

if(BUILD_TESTING)
    add_executable(kmaudio-spectrum-test tests/spectrum.cpp src/spectrum.cpp src/spectrum_datagram.cpp)
    target_compile_features(kmaudio-spectrum-test PRIVATE cxx_std_17)
    target_compile_definitions(kmaudio-spectrum-test PRIVATE KMAUDIO_STATIC_DEFINE)
    target_include_directories(kmaudio-spectrum-test PRIVATE
        src include "${CMAKE_CURRENT_BINARY_DIR}/include")
    add_test(NAME kmaudio.spectrum COMMAND kmaudio-spectrum-test)
    add_executable(kmaudio-timing-test tests/scheduled_output.cpp src/scheduled_output.cpp)
    target_compile_features(kmaudio-timing-test PRIVATE cxx_std_17)
    target_compile_definitions(kmaudio-timing-test PRIVATE KMAUDIO_STATIC_DEFINE)
    target_include_directories(kmaudio-timing-test PRIVATE
        src include "${CMAKE_CURRENT_BINARY_DIR}/include")
    target_link_libraries(kmaudio-timing-test PRIVATE Threads::Threads)
    add_test(NAME kmaudio.timing COMMAND kmaudio-timing-test)
    add_executable(kmaudio-capture-timing-test tests/capture_timing.cpp src/sample_queue.cpp)
    target_compile_features(kmaudio-capture-timing-test PRIVATE cxx_std_17)
    target_compile_definitions(kmaudio-capture-timing-test PRIVATE KMAUDIO_STATIC_DEFINE)
    target_include_directories(kmaudio-capture-timing-test PRIVATE
        src include "${CMAKE_CURRENT_BINARY_DIR}/include")
    add_test(NAME kmaudio.capture-timing COMMAND kmaudio-capture-timing-test)
endif()

install(TARGETS KMaudio KMaudioProtocol EXPORT KMaudioTargets
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
)
install(FILES include/KMaudio/KMaudio.hpp include/KMaudio/AudioProtocol.hpp
              include/KMaudio/SpectrumDatagram.hpp include/KMaudio/SpectrumPacket.hpp
              "${CMAKE_CURRENT_BINARY_DIR}/include/KMaudio/export.hpp"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/KMaudio"
)
set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/KMaudio")
install(EXPORT KMaudioTargets NAMESPACE KMaudio:: DESTINATION "${package_dir}")
configure_package_config_file(cmake/KMaudioConfig.cmake.in KMaudioConfig.cmake
    INSTALL_DESTINATION "${package_dir}")
write_basic_package_version_file(KMaudioConfigVersion.cmake COMPATIBILITY SameMajorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/KMaudioConfig.cmake"
              "${CMAKE_CURRENT_BINARY_DIR}/KMaudioConfigVersion.cmake"
    DESTINATION "${package_dir}"
)
install(FILES "${kmaudio_liquid_SOURCE_DIR}/LICENSE"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/KMaudio/licenses" RENAME LiquidDSP.txt)
install(FILES "${kmaudio_miniaudio_SOURCE_DIR}/LICENSE"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/KMaudio/licenses" RENAME miniaudio.txt)

install(FILES "${LWKIT_PROTOCOL_INCLUDE_DIR}/lwkit/ModuleEvent.hpp"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/lwkit")

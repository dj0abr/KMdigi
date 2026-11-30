cmake_minimum_required(VERSION 3.20)
project(KMrtty VERSION 1.2.0 LANGUAGES C CXX)

find_path(LWKIT_PROTOCOL_INCLUDE_DIR lwkit/ModuleEvent.hpp
    HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../common/include" REQUIRED)

include(CMakePackageConfigHelpers)
include(FetchContent)
include(GenerateExportHeader)
include(GNUInstallDirs)
include(CTest)

option(KMRTTY_BUILD_GUI "Build the Qt RTTY test program" OFF)
set(KMRTTY_LIQUID_REF "10041f70cebbe3b97887e75bb41e48b73dda1b23"
    CACHE STRING "LiquidDSP Git branch, tag or commit for standalone builds")
set(KMRTTY_LIQUID_BUILD_DIR "" CACHE PATH "Existing ABI-compatible LiquidDSP static build")
set(KMRTTY_LIQUID_LICENSE "" CACHE FILEPATH "License file for the existing LiquidDSP build")

if(KMRTTY_LIQUID_BUILD_DIR)
    set(liquid_archive "${KMRTTY_LIQUID_BUILD_DIR}/${CMAKE_STATIC_LIBRARY_PREFIX}liquid${CMAKE_STATIC_LIBRARY_SUFFIX}")
    if(NOT EXISTS "${liquid_archive}" OR NOT EXISTS "${KMRTTY_LIQUID_BUILD_DIR}/liquid/liquid.h"
       OR NOT EXISTS "${KMRTTY_LIQUID_LICENSE}")
        message(FATAL_ERROR "Set KMRTTY_LIQUID_BUILD_DIR to a built LiquidDSP static archive and "
                            "KMRTTY_LIQUID_LICENSE to its license file")
    endif()
    add_library(liquid::liquid-static STATIC IMPORTED)
    set_target_properties(liquid::liquid-static PROPERTIES
        IMPORTED_LOCATION "${liquid_archive}"
        INTERFACE_INCLUDE_DIRECTORIES "${KMRTTY_LIQUID_BUILD_DIR}"
    )
    set(liquid_license "${KMRTTY_LIQUID_LICENSE}")
else()
    FetchContent_Declare(kmrtty_liquid
        GIT_REPOSITORY https://github.com/jgaeddert/liquid-dsp.git
        GIT_TAG "${KMRTTY_LIQUID_REF}"
        SOURCE_SUBDIR kmrtty-source-only
    )
    FetchContent_MakeAvailable(kmrtty_liquid)

    function(add_kmrtty_liquid)
        set(CMAKE_POSITION_INDEPENDENT_CODE ON)
        set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build shared LiquidDSP" FORCE)
        set(BUILD_STATIC_LIBS ON CACHE BOOL "Build static LiquidDSP" FORCE)
        foreach(option BUILD_EXAMPLES BUILD_AUTOTESTS BUILD_BENCHMARKS BUILD_SANDBOX
                       BUILD_DOC ENABLE_SIMD FIND_THREADS FIND_FFTW ENABLE_LOGGING)
            set(${option} OFF CACHE BOOL "Disabled for KMrtty's LiquidDSP build" FORCE)
        endforeach()
        add_subdirectory("${kmrtty_liquid_SOURCE_DIR}" "${kmrtty_liquid_BINARY_DIR}" EXCLUDE_FROM_ALL)
        if(MINGW)
            if(TARGET core)
                target_include_directories(core PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/mingw-compat")
            endif()
            foreach(property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
                get_target_property(dependencies liquid-static ${property})
                if(dependencies)
                    list(REMOVE_ITEM dependencies c m)
                    set_property(TARGET liquid-static PROPERTY ${property} "${dependencies}")
                endif()
            endforeach()
        endif()
    endfunction()
    add_kmrtty_liquid()
    set(liquid_license "${kmrtty_liquid_SOURCE_DIR}/LICENSE")
endif()

find_package(Threads REQUIRED)
add_library(KMrtty SHARED src/KMrtty.cpp src/ita2.cpp src/modem.cpp src/udp.cpp)
add_library(KMrtty::KMrtty ALIAS KMrtty)
target_include_directories(KMrtty PRIVATE "${LWKIT_PROTOCOL_INCLUDE_DIR}")
target_compile_features(KMrtty PUBLIC cxx_std_17)
set_target_properties(KMrtty PROPERTIES
    VERSION "${PROJECT_VERSION}"
    SOVERSION "${PROJECT_VERSION_MAJOR}"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    CXX_EXTENSIONS OFF
)
generate_export_header(KMrtty EXPORT_FILE_NAME "${CMAKE_CURRENT_BINARY_DIR}/include/KMrtty/export.hpp")
target_include_directories(KMrtty PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
)
target_link_libraries(KMrtty PRIVATE Threads::Threads liquid::liquid-static)
if(WIN32)
    target_compile_definitions(KMrtty PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(KMrtty PRIVATE ws2_32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(KMrtty PRIVATE m)
    target_link_options(KMrtty PRIVATE "LINKER:--exclude-libs,ALL")
endif()

if(KMRTTY_BUILD_GUI)
    find_package(KMaudio 1 CONFIG REQUIRED)
    find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets Network)
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Network)
    add_executable(kmrtty-test WIN32 gui/main.cpp)
    target_link_libraries(kmrtty-test PRIVATE KMrtty::KMrtty KMaudio::KMaudio
        Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network)
    if(WIN32)
        add_custom_command(TARGET kmrtty-test POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:KMaudio::KMaudio>" "$<TARGET_FILE_DIR:kmrtty-test>"
            VERBATIM)
        install(FILES "$<TARGET_FILE:KMaudio::KMaudio>" DESTINATION "${CMAKE_INSTALL_BINDIR}")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set_target_properties(kmrtty-test PROPERTIES
            INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
    endif()
    install(TARGETS kmrtty-test RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

if(BUILD_TESTING)
    add_executable(kmrtty-udp-test tests/udp_loopback.cpp src/udp.cpp)
    target_include_directories(kmrtty-udp-test PRIVATE src)
    target_link_libraries(kmrtty-udp-test PRIVATE KMrtty::KMrtty Threads::Threads)
    if(WIN32)
        target_compile_definitions(kmrtty-udp-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(kmrtty-udp-test PRIVATE ws2_32)
    endif()
    add_test(NAME kmrtty.udp-loopback COMMAND kmrtty-udp-test)
    set_tests_properties(kmrtty.udp-loopback PROPERTIES TIMEOUT 20)
endif()

install(TARGETS KMrtty EXPORT KMrttyTargets
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
)
install(FILES include/KMrtty/KMrtty.hpp include/KMrtty/RttyProtocol.hpp
    "${CMAKE_CURRENT_BINARY_DIR}/include/KMrtty/export.hpp"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/KMrtty")
set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/KMrtty")
install(EXPORT KMrttyTargets NAMESPACE KMrtty:: DESTINATION "${package_dir}")
configure_package_config_file(cmake/KMrttyConfig.cmake.in KMrttyConfig.cmake
    INSTALL_DESTINATION "${package_dir}")
write_basic_package_version_file(KMrttyConfigVersion.cmake COMPATIBILITY SameMajorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/KMrttyConfig.cmake"
              "${CMAKE_CURRENT_BINARY_DIR}/KMrttyConfigVersion.cmake"
    DESTINATION "${package_dir}")
install(FILES "${liquid_license}" DESTINATION "${CMAKE_INSTALL_DATADIR}/KMrtty/licenses"
    RENAME LiquidDSP.txt)

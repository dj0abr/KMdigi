cmake_minimum_required(VERSION 3.20)
project(KMdigi VERSION 0.5.0 LANGUAGES CXX)

include(CTest)
include(GNUInstallDirs)

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets Network)
if(QT_VERSION_MAJOR EQUAL 5)
    find_package(Qt5 5.15 REQUIRED COMPONENTS Widgets Network Concurrent)
else()
    find_package(Qt6 REQUIRED COMPONENTS Widgets Network Concurrent)
endif()
find_package(JPEG REQUIRED)
find_package(KMaudio 1.9 CONFIG REQUIRED)
find_package(KMrtty 1.2 CONFIG REQUIRED)
find_package(KMsstv 1.3 CONFIG REQUIRED)
find_package(KMkgstv 1.4 CONFIG REQUIRED)
find_package(KMhsmodem 1.4 CONFIG REQUIRED)
find_package(KMwaterfalltext 1 CONFIG REQUIRED)
find_package(KMpskbake 1 CONFIG REQUIRED)
find_package(KMmmbake 1.1 CONFIG REQUIRED)
find_package(libft8 0.3.4 CONFIG REQUIRED)

# Use the Qt installation's standard German dialog translations.
get_target_property(qmake Qt${QT_VERSION_MAJOR}::qmake IMPORTED_LOCATION)
execute_process(COMMAND "${qmake}" -query QT_INSTALL_TRANSLATIONS
    OUTPUT_VARIABLE qt_translations_dir OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
if(NOT EXISTS "${qt_translations_dir}/qtbase_de.qm")
    message(FATAL_ERROR "qtbase_de.qm is missing. Install the German translations for Qt ${QT_VERSION_MAJOR}.")
endif()
get_filename_component(qt_bin_dir "${qmake}" DIRECTORY)
find_program(KMDIGI_LRELEASE NAMES lrelease lrelease-qt${QT_VERSION_MAJOR} lrelease${QT_VERSION_MAJOR}
    NAMES_PER_DIR HINTS "${qt_bin_dir}" "${qt_bin_dir}/../libexec"
        "/usr/lib/qt${QT_VERSION_MAJOR}/bin" "/usr/lib/qt6/bin" REQUIRED)
foreach(language IN ITEMS de en)
    set(ts "${CMAKE_CURRENT_SOURCE_DIR}/translations/kmdigi_${language}.ts")
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/kmdigi_${language}.qm"
        COMMAND "${KMDIGI_LRELEASE}" "${ts}" -qm "${CMAKE_CURRENT_BINARY_DIR}/kmdigi_${language}.qm"
        DEPENDS "${ts}" VERBATIM)
endforeach()
configure_file(translations/kmdigi_translations.qrc.in kmdigi_translations.qrc @ONLY)
qt_add_resources(translation_resources "${CMAKE_CURRENT_BINARY_DIR}/kmdigi_translations.qrc")
qt_add_resources(sat_map_resources resources/sat_map.qrc)
qt_add_resources(sat_filter_resources resources/sat_filter.qrc)

add_subdirectory("../sattracker" "${CMAKE_CURRENT_BINARY_DIR}/sattracker")

add_library(kmdigi_ui STATIC
    src/language.cpp ${translation_resources}
    src/window.cpp src/settings.cpp src/setup_dialog.cpp src/radio.cpp src/waterfall.cpp src/constellation_plot.cpp
    src/rig_control.cpp src/rig_setup.cpp
    src/audio_interface.cpp src/udp_rxtx.cpp src/ft4_8.cpp src/ft4_8_interface.cpp
    src/modes.cpp src/udp_modem.cpp src/image_view.cpp src/overlay_editor.cpp
    src/rtty.cpp src/rtty_interface.cpp src/sstv.cpp src/sstv_interface.cpp
    src/kgstv.cpp src/kgstv_interface.cpp src/hsmodem_interface.cpp src/hsmodem_jpeg.cpp
    src/waterfall_text.cpp src/waterfall_text_interface.cpp src/pskbake.cpp src/mmbake.cpp
    src/sat_tracker_page.cpp src/sat_map_page.cpp ${sat_map_resources}
    src/sat_filter_dialog.cpp src/satellite_filters.cpp ${sat_filter_resources}
)
target_compile_features(kmdigi_ui PUBLIC cxx_std_20)
target_compile_definitions(kmdigi_ui PRIVATE
    KMDIGI_VERSION="${PROJECT_VERSION}" KMDIGI_LIBFT8_VERSION="${libft8_VERSION}")
set_target_properties(kmdigi_ui PROPERTIES AUTOMOC ON CXX_EXTENSIONS OFF)
target_include_directories(kmdigi_ui PUBLIC src)
set(module_libraries KMaudio::KMaudio KMrtty::KMrtty KMsstv::KMsstv KMkgstv::KMkgstv
    KMhsmodem::KMhsmodem KMwaterfalltext::KMwaterfalltext KMpskbake::KMpskbake KMmmbake::KMmmbake
    libft8::libft8)
target_link_libraries(kmdigi_ui PUBLIC Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::Network ${module_libraries}
    PRIVATE Qt${QT_VERSION_MAJOR}::Concurrent JPEG::JPEG kmdigi_sat_tracker)

add_executable(KMdigi WIN32 src/main.cpp)
target_link_libraries(KMdigi PRIVATE kmdigi_ui)
install(TARGETS KMdigi RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
if(WIN32)
    foreach(module IN LISTS module_libraries)
        add_custom_command(TARGET KMdigi POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:${module}>"
                "$<TARGET_FILE_DIR:KMdigi>" VERBATIM)
        install(FILES "$<TARGET_FILE:${module}>" DESTINATION "${CMAKE_INSTALL_BINDIR}")
    endforeach()
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_target_properties(KMdigi PROPERTIES INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
    foreach(module IN LISTS module_libraries)
        install(FILES "$<TARGET_FILE:${module}>" DESTINATION "${CMAKE_INSTALL_LIBDIR}"
            RENAME "$<TARGET_SONAME_FILE_NAME:${module}>")
    endforeach()
endif()

if(BUILD_TESTING)
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Test)
    add_executable(kmdigi-integration tests/integration.cpp)
    target_link_libraries(kmdigi-integration PRIVATE kmdigi_ui kmdigi_sat_tracker Qt${QT_VERSION_MAJOR}::Test)
    set_target_properties(kmdigi-integration PROPERTIES AUTOMOC ON)
    if(WIN32)
        add_dependencies(kmdigi-integration KMdigi)
    endif()
    add_test(NAME kmdigi.integration COMMAND kmdigi-integration)
    set_tests_properties(kmdigi.integration PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
endif()

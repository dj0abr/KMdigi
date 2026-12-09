include(FetchContent)

if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

# Build only the library sources. The upstream project also builds a shared
# library and examples and fetches GoogleTest during configuration.
FetchContent_Declare(lwkit_libsgp4
    URL https://codeload.github.com/dnwrnr/sgp4/tar.gz/refs/tags/v3.0
    URL_HASH SHA256=53a1ab9c2ce860af15dd8397cb4a7a1904560d72c7a78c748a34ce2755b0f301
    SOURCE_SUBDIR cmake)
FetchContent_MakeAvailable(lwkit_libsgp4)

set(libsgp4_sources
    CoordGeodetic.cpp CoordTopocentric.cpp CsvTleLoader.cpp DateTime.cpp
    DecayedException.cpp Eci.cpp Globals.cpp Observer.cpp OrbitalElements.cpp
    SGP4.cpp SatelliteException.cpp SolarPosition.cpp TimeSpan.cpp
    TleException.cpp Util.cpp Vector.cpp)
list(TRANSFORM libsgp4_sources PREPEND "${lwkit_libsgp4_SOURCE_DIR}/libsgp4/")

# libsgp4 3.0 uses the process locale for GP decimals. Qt may set that locale
# to one with a decimal comma, but the feeds always use a decimal point.
file(READ "${lwkit_libsgp4_SOURCE_DIR}/libsgp4/Tle.cpp" tle_source)
string(FIND "${tle_source}" "value = std::stod(field, &pos);" locale_sensitive_conversion)
if(locale_sensitive_conversion EQUAL -1)
    message(FATAL_ERROR "Could not apply the libsgp4 GP numeric locale fix.")
endif()
string(REPLACE "value = std::stod(field, &pos);" [=[// Modified by LWKit to parse GP decimals independently of the process locale.
            std::istringstream input(field);
            input.imbue(std::locale::classic());
            if (!(input >> value))
            {
                throw std::invalid_argument("Invalid CSV number");
            }
            pos = input.eof() ? field.size() : static_cast<std::string::size_type>(input.tellg());]=]
    tle_source "${tle_source}")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/Tle.cpp" CONTENT "${tle_source}" @ONLY)

add_library(lwkit_sgp4 STATIC ${libsgp4_sources} "${CMAKE_CURRENT_BINARY_DIR}/Tle.cpp")
target_compile_features(lwkit_sgp4 PUBLIC cxx_std_17)
target_include_directories(lwkit_sgp4 SYSTEM PUBLIC "${lwkit_libsgp4_SOURCE_DIR}")
target_include_directories(lwkit_sgp4 PRIVATE "${lwkit_libsgp4_SOURCE_DIR}/libsgp4")
set_target_properties(lwkit_sgp4 PROPERTIES CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)

add_library(kmdigi_sat_tracker STATIC tracker.cpp)
target_compile_features(kmdigi_sat_tracker PUBLIC cxx_std_20)
target_include_directories(kmdigi_sat_tracker PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
set_target_properties(kmdigi_sat_tracker PROPERTIES CXX_EXTENSIONS OFF)
target_link_libraries(kmdigi_sat_tracker PRIVATE lwkit_sgp4 Qt${QT_VERSION_MAJOR}::Network)

install(FILES "${lwkit_libsgp4_SOURCE_DIR}/LICENSE" DESTINATION licenses/libsgp4)

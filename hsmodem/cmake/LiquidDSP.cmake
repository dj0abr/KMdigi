set(KMHSMODEM_LIQUID_INCLUDE_DIR "" CACHE PATH "Include directory of an existing LiquidDSP 1.8.3 build")
set(KMHSMODEM_LIQUID_LIBRARY "" CACHE FILEPATH "Static library of an existing LiquidDSP 1.8.3 build")
set(KMHSMODEM_LIQUID_LICENSE "" CACHE FILEPATH "License for an existing LiquidDSP build")

if(KMHSMODEM_LIQUID_INCLUDE_DIR OR KMHSMODEM_LIQUID_LIBRARY OR KMHSMODEM_LIQUID_LICENSE)
    if(NOT EXISTS "${KMHSMODEM_LIQUID_INCLUDE_DIR}/liquid/liquid.h" OR
       NOT EXISTS "${KMHSMODEM_LIQUID_LIBRARY}" OR NOT EXISTS "${KMHSMODEM_LIQUID_LICENSE}")
        message(FATAL_ERROR "Specify a matching LiquidDSP header, static library and license")
    endif()
    add_library(kmhsmodem_liquid STATIC IMPORTED)
    set_target_properties(kmhsmodem_liquid PROPERTIES
        IMPORTED_LOCATION "${KMHSMODEM_LIQUID_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${KMHSMODEM_LIQUID_INCLUDE_DIR}")
    if(UNIX)
        target_link_libraries(kmhsmodem_liquid INTERFACE m)
    endif()
    set(liquid_license "${KMHSMODEM_LIQUID_LICENSE}")
else()
    include(FetchContent)
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    FetchContent_Declare(kmhsmodem_liquid_src
        URL https://codeload.github.com/jgaeddert/liquid-dsp/tar.gz/refs/tags/v1.8.3
        URL_HASH SHA256=18fa83b73db8bb6fe6ea0376e4b5aecf8645970f4604d10d9dadbf609f3f95e2
        SOURCE_SUBDIR fetch-only)
    FetchContent_MakeAvailable(kmhsmodem_liquid_src)

    function(add_hsmodem_liquid)
        set(CMAKE_POSITION_INDEPENDENT_CODE ON)
        set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
        set(BUILD_SHARED_LIBS OFF)
        set(BUILD_STATIC_LIBS ON)
        foreach(option BUILD_EXAMPLES BUILD_AUTOTESTS BUILD_BENCHMARKS BUILD_SANDBOX
                       BUILD_DOC ENABLE_SIMD FIND_THREADS FIND_FFTW ENABLE_LOGGING)
            set(${option} OFF)
        endforeach()
        add_subdirectory("${kmhsmodem_liquid_src_SOURCE_DIR}" "${kmhsmodem_liquid_src_BINARY_DIR}"
            EXCLUDE_FROM_ALL)
        if(MINGW)
            target_include_directories(core PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/mingw-compat")
            foreach(property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
                get_target_property(dependencies liquid-static ${property})
                list(REMOVE_ITEM dependencies c m)
                set_property(TARGET liquid-static PROPERTY ${property} "${dependencies}")
            endforeach()
        endif()
    endfunction()
    add_hsmodem_liquid()
    add_library(kmhsmodem_liquid ALIAS liquid-static)
    set(liquid_license "${kmhsmodem_liquid_src_SOURCE_DIR}/LICENSE")
endif()

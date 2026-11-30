set(KMKGSTV_LIQUID_BUILD_DIR "" CACHE PATH "Existing LiquidDSP static build with generated header")
set(KMKGSTV_LIQUID_LICENSE "" CACHE FILEPATH "License file for a reused static LiquidDSP build")
set(KMKGSTV_LIQUID_REF "10041f70cebbe3b97887e75bb41e48b73dda1b23"
    CACHE STRING "LiquidDSP revision used when building from source")

if(KMKGSTV_LIQUID_BUILD_DIR)
    set(archive "${KMKGSTV_LIQUID_BUILD_DIR}/${CMAKE_STATIC_LIBRARY_PREFIX}liquid${CMAKE_STATIC_LIBRARY_SUFFIX}")
    if(NOT EXISTS "${archive}" OR NOT EXISTS "${KMKGSTV_LIQUID_BUILD_DIR}/liquid/liquid.h"
       OR NOT EXISTS "${KMKGSTV_LIQUID_LICENSE}")
        message(FATAL_ERROR "Specify an ABI-compatible static LiquidDSP build and its license")
    endif()
    add_library(kmkgstv_liquid STATIC IMPORTED)
    set_target_properties(kmkgstv_liquid PROPERTIES
        IMPORTED_LOCATION "${archive}"
        INTERFACE_INCLUDE_DIRECTORIES "${KMKGSTV_LIQUID_BUILD_DIR}")
    set(liquid_license "${KMKGSTV_LIQUID_LICENSE}")
else()
    if(NOT WIN32)
        find_path(KMKGSTV_LIQUID_INCLUDE_DIR liquid/liquid.h)
        find_library(KMKGSTV_LIQUID_LIBRARY liquid)
    endif()
    if(KMKGSTV_LIQUID_INCLUDE_DIR AND KMKGSTV_LIQUID_LIBRARY)
        add_library(kmkgstv_liquid UNKNOWN IMPORTED)
        set_target_properties(kmkgstv_liquid PROPERTIES
            IMPORTED_LOCATION "${KMKGSTV_LIQUID_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${KMKGSTV_LIQUID_INCLUDE_DIR}")
    else()
        include(FetchContent)
        FetchContent_Declare(kmkgstv_liquid_src
            GIT_REPOSITORY https://github.com/jgaeddert/liquid-dsp.git
            GIT_TAG "${KMKGSTV_LIQUID_REF}" SOURCE_SUBDIR fetch-only)
        FetchContent_MakeAvailable(kmkgstv_liquid_src)
        function(add_kgstv_liquid)
            set(CMAKE_POSITION_INDEPENDENT_CODE ON)
            set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
            set(BUILD_SHARED_LIBS OFF)
            set(BUILD_STATIC_LIBS ON)
            foreach(knob BUILD_EXAMPLES BUILD_AUTOTESTS BUILD_BENCHMARKS BUILD_SANDBOX
                         BUILD_DOC ENABLE_SIMD FIND_THREADS FIND_FFTW ENABLE_LOGGING)
                set(${knob} OFF)
            endforeach()
            add_subdirectory("${kmkgstv_liquid_src_SOURCE_DIR}" "${kmkgstv_liquid_src_BINARY_DIR}"
                EXCLUDE_FROM_ALL)
            if(MINGW)
                target_include_directories(core PRIVATE "${PROJECT_SOURCE_DIR}/cmake/mingw-compat")
                foreach(property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
                    get_target_property(dependencies liquid-static ${property})
                    list(REMOVE_ITEM dependencies c m)
                    set_property(TARGET liquid-static PROPERTY ${property} "${dependencies}")
                endforeach()
            endif()
        endfunction()
        add_kgstv_liquid()
        add_library(kmkgstv_liquid ALIAS liquid-static)
        set(liquid_license "${kmkgstv_liquid_src_SOURCE_DIR}/LICENSE")
    endif()
endif()

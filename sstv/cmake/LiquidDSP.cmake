set(KMSSTV_LIQUID_REF "10041f70cebbe3b97887e75bb41e48b73dda1b23"
    CACHE STRING "LiquidDSP Git revision")
set(KMSSTV_LIQUID_BUILD_DIR "" CACHE PATH "Existing ABI-compatible LiquidDSP static build")
set(KMSSTV_LIQUID_LICENSE "" CACHE FILEPATH "License for the existing LiquidDSP build")

if(KMSSTV_LIQUID_BUILD_DIR)
    set(archive "${KMSSTV_LIQUID_BUILD_DIR}/${CMAKE_STATIC_LIBRARY_PREFIX}liquid${CMAKE_STATIC_LIBRARY_SUFFIX}")
    if(NOT EXISTS "${archive}" OR NOT EXISTS "${KMSSTV_LIQUID_BUILD_DIR}/liquid/liquid.h"
       OR NOT EXISTS "${KMSSTV_LIQUID_LICENSE}")
        message(FATAL_ERROR "Specify a static LiquidDSP build and its LICENSE file")
    endif()
    add_library(liquid::liquid-static STATIC IMPORTED)
    set_target_properties(liquid::liquid-static PROPERTIES
        IMPORTED_LOCATION "${archive}"
        INTERFACE_INCLUDE_DIRECTORIES "${KMSSTV_LIQUID_BUILD_DIR}"
    )
    set(liquid_license "${KMSSTV_LIQUID_LICENSE}")
else()
    include(FetchContent)
    FetchContent_Declare(kmsstv_liquid
        GIT_REPOSITORY https://github.com/jgaeddert/liquid-dsp.git
        GIT_TAG "${KMSSTV_LIQUID_REF}"
        SOURCE_SUBDIR fetch-sources-only
    )
    FetchContent_MakeAvailable(kmsstv_liquid)

    function(add_sstv_liquid)
        set(CMAKE_POSITION_INDEPENDENT_CODE ON)
        set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
        set(BUILD_SHARED_LIBS OFF)
        set(BUILD_STATIC_LIBS ON)
        foreach(option BUILD_EXAMPLES BUILD_AUTOTESTS BUILD_BENCHMARKS BUILD_SANDBOX
                       BUILD_DOC ENABLE_SIMD FIND_THREADS FIND_FFTW ENABLE_LOGGING)
            set(${option} OFF)
        endforeach()
        add_subdirectory("${kmsstv_liquid_SOURCE_DIR}" "${kmsstv_liquid_BINARY_DIR}" EXCLUDE_FROM_ALL)
        if(MINGW)
            target_include_directories(core PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/mingw-compat")
            # The MinGW driver already links the C runtime and its math functions.
            foreach(property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
                get_target_property(dependencies liquid-static ${property})
                list(REMOVE_ITEM dependencies c m)
                set_property(TARGET liquid-static PROPERTY ${property} "${dependencies}")
            endforeach()
        endif()
    endfunction()

    add_sstv_liquid()
    set(liquid_license "${kmsstv_liquid_SOURCE_DIR}/LICENSE")
endif()

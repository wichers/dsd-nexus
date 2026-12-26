# =============================================================================
# libdsdpcm_core - C++ DSD-to-PCM core library
# =============================================================================
cmake_minimum_required(VERSION 3.20)

project(libdsdpcm_core LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# =============================================================================
# Source files
# =============================================================================
set(DSDPCM_CORE_SOURCES
    binding/dsdpcm_decoder.cpp
    binding/dsdpcm_engine.cpp
)

# Header files (for IDE project display)
set(DSDPCM_CORE_HEADERS
    binding/dsdpcm_decoder.h
    binding/dsdpcm_engine.h
    dsdpcm_converter.h
    dsdpcm_converter_multistage.h
    dsdpcm_converter_direct.h
    dsdpcm_converter_user.h
    dsdpcm_filter_setup.h
    dsdpcm_constants.h
    dsdpcm_fir.h
    dsdpcm_simd.h
    pcmpcm_fir.h
)

# =============================================================================
# Create static library
# =============================================================================
add_library(dsdpcm_core STATIC ${DSDPCM_CORE_SOURCES} ${DSDPCM_CORE_HEADERS})

# Alias for namespace-style usage
add_library(dsdpcm::core ALIAS dsdpcm_core)

# =============================================================================
# Include directories
# =============================================================================
target_include_directories(dsdpcm_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/binding>
        $<INSTALL_INTERFACE:include/libdsdpcm_core>
)

# =============================================================================
# Link dependencies
# =============================================================================
# Link math library on Unix
if(NOT WIN32)
    target_link_libraries(dsdpcm_core PRIVATE m)
endif()

# =============================================================================
# Compiler options
# =============================================================================
if(MSVC)
    target_compile_options(dsdpcm_core PRIVATE
        /W4
        /wd4100  # unreferenced formal parameter
        /wd4244  # conversion from 'type1' to 'type2', possible loss of data
        /wd4267  # conversion from 'size_t' to 'type', possible loss of data
    )
else()
    target_compile_options(dsdpcm_core PRIVATE
        -Wall
        -Wextra
        -Wno-unused-parameter
        -Wno-sign-compare  # Suppress unsigned comparison warnings (external code)
        -Wno-type-limits   # Suppress 'unsigned < 0' warnings (external code)
    )
endif()

# =============================================================================
# Library properties
# =============================================================================
set_target_properties(dsdpcm_core PROPERTIES
    OUTPUT_NAME "dsdpcm_core"
    ARCHIVE_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/lib/Debug
    ARCHIVE_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/lib/Release
    ARCHIVE_OUTPUT_DIRECTORY_RELWITHDEBINFO ${CMAKE_BINARY_DIR}/lib/RelWithDebInfo
    ARCHIVE_OUTPUT_DIRECTORY_MINSIZEREL ${CMAKE_BINARY_DIR}/lib/MinSizeRel
)

# =============================================================================
# Installation
# =============================================================================
include(GNUInstallDirs)

install(TARGETS dsdpcm_core
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

install(FILES ${DSDPCM_CORE_HEADERS}
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/libdsdpcm_core
)

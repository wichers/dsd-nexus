# =============================================================================
# libdsdpcm_core - C++ DSD-to-PCM core library (with TBB)
# =============================================================================
cmake_minimum_required(VERSION 3.20)

project(libdsdpcm_core LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# =============================================================================
# Find or Fetch TBB
# =============================================================================
set(TBB_FOUND FALSE)

# Check for Intel oneAPI TBB installation first
if(DEFINED ENV{TBBROOT})
    set(TBB_ROOT "$ENV{TBBROOT}")
elseif(DEFINED ENV{TBB_ROOT})
    set(TBB_ROOT "$ENV{TBB_ROOT}")
elseif(WIN32)
    # Standard Intel oneAPI installation paths on Windows
    set(TBB_SEARCH_PATHS
        "C:/Program Files (x86)/Intel/oneAPI/tbb/latest"
        "C:/Program Files/Intel/oneAPI/tbb/latest"
    )
    foreach(path ${TBB_SEARCH_PATHS})
        if(EXISTS "${path}/include/tbb/tbb.h")
            set(TBB_ROOT "${path}")
            break()
        endif()
    endforeach()
else()
    # Standard Intel oneAPI installation paths on Linux
    set(TBB_SEARCH_PATHS
        "/opt/intel/oneapi/tbb/latest"
        "/opt/intel/tbb"
    )
    foreach(path ${TBB_SEARCH_PATHS})
        if(EXISTS "${path}/include/tbb/tbb.h")
            set(TBB_ROOT "${path}")
            break()
        endif()
    endforeach()
endif()

# Add Intel oneAPI TBB to CMAKE_PREFIX_PATH if found
if(TBB_ROOT)
    message(STATUS "Found Intel oneAPI TBB at: ${TBB_ROOT}")
    list(APPEND CMAKE_PREFIX_PATH "${TBB_ROOT}")
endif()

# Try CMake config first (Windows, installed TBB, Intel oneAPI)
find_package(TBB CONFIG QUIET)
if(TBB_FOUND)
    if(TBB_ROOT)
        message(STATUS "libdsdpcm: TBB support enabled (Intel oneAPI)")
    else()
        message(STATUS "libdsdpcm: TBB support enabled (system CMake config)")
    endif()
else()
    # Try pkg-config (Linux system packages like libtbb-dev)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(TBB QUIET tbb)
        if(TBB_FOUND)
            # Create imported target for consistency
            add_library(TBB::tbb INTERFACE IMPORTED)
            set_target_properties(TBB::tbb PROPERTIES
                INTERFACE_INCLUDE_DIRECTORIES "${TBB_INCLUDE_DIRS}"
                INTERFACE_LINK_LIBRARIES "${TBB_LIBRARIES}"
            )
            message(STATUS "libdsdpcm: TBB support enabled (system pkg-config: ${TBB_LIBRARIES})")
        endif()
    endif()
endif()

# Fall back to FetchContent if system TBB not found
if(NOT TBB_FOUND)
    message(STATUS "libdsdpcm: System TBB not found, fetching from GitHub...")
    include(FetchContent)
    FetchContent_Declare(
        tbb
        GIT_REPOSITORY https://github.com/uxlfoundation/oneTBB.git
        GIT_TAG v2021.13.0
        GIT_SHALLOW TRUE
    )
    # Disable TBB tests and examples
    set(TBB_TEST OFF CACHE BOOL "" FORCE)
    set(TBB_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(TBB_STRICT OFF CACHE BOOL "" FORCE)

    # Keep TBB as static (third-party dependency) using save/restore
    # to avoid globally overriding BUILD_SHARED_LIBS
    set(_saved_BUILD_SHARED_LIBS ${BUILD_SHARED_LIBS})
    set(BUILD_SHARED_LIBS OFF)
    FetchContent_MakeAvailable(tbb)
    set(BUILD_SHARED_LIBS ${_saved_BUILD_SHARED_LIBS})

    # Suppress warnings from all TBB targets (external library)
    set(_tbb_targets tbb tbbmalloc tbbmalloc_proxy tbbbind)
    foreach(_target ${_tbb_targets})
        if(TARGET ${_target})
            if(MSVC)
                target_compile_options(${_target} PRIVATE /W0)
            else()
                target_compile_options(${_target} PRIVATE -w)
            endif()
        endif()
    endforeach()

    message(STATUS "libdsdpcm: TBB support enabled (fetched from GitHub)")
endif()

# =============================================================================
# Source files
# =============================================================================
set(DSDPCM_CORE_SOURCES
    binding/dsdpcm_decoder.cpp
    binding/dsdpcm_engine_tbb.cpp
)

# Header files (for IDE project display)
set(DSDPCM_CORE_HEADERS
    binding/dsdpcm_decoder.h
    binding/dsdpcm_engine_tbb.h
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
target_link_libraries(dsdpcm_core PUBLIC TBB::tbb)

# Mark TBB headers as system includes to suppress warnings from external library
get_target_property(TBB_INCLUDE_DIRS TBB::tbb INTERFACE_INCLUDE_DIRECTORIES)
if(TBB_INCLUDE_DIRS)
    target_include_directories(dsdpcm_core SYSTEM PRIVATE ${TBB_INCLUDE_DIRS})
endif()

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

# Programs on Windows look for a shared TBB next to themselves
get_target_property(_tbb_type TBB::tbb TYPE)
if(WIN32 AND _tbb_type STREQUAL "SHARED_LIBRARY")
    add_custom_command(TARGET dsdpcm_core POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:TBB::tbb>" "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
        VERBATIM
    )
    install(FILES "$<TARGET_FILE:TBB::tbb>"
        DESTINATION ${CMAKE_INSTALL_BINDIR}
        COMPONENT dsd_application
    )
endif()

install(TARGETS dsdpcm_core
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

install(FILES ${DSDPCM_CORE_HEADERS}
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/libdsdpcm_core
)

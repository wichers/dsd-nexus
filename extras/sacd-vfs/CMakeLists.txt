# =============================================================================
# sacd-vfs - Cross-platform FUSE adapter for SACD Overlay VFS
#
# Supports:
#   - Linux/macOS: Native libfuse3
#   - Windows: WinFSP FUSE compatibility layer
# =============================================================================

cmake_minimum_required(VERSION 3.16)

# =============================================================================
# Platform Detection and FUSE Integration
# =============================================================================

if(WIN32)
    # Windows: Use WinFSP FUSE compatibility layer
    message(STATUS "sacd-vfs: Configuring for Windows (WinFSP)")

    # Option to specify WinFSP location
    option(WINFSP_PATH "Path to WinFSP installation" "")

    # Search for WinFSP
    if(WINFSP_PATH)
        set(WINFSP_SEARCH_PATHS "${WINFSP_PATH}")
    else()
        set(WINFSP_SEARCH_PATHS
            "$ENV{ProgramFiles\(x86\)}/WinFsp"
            "$ENV{ProgramFiles}/WinFsp"
            "$ENV{ProgramW6432}/WinFsp"
            "${CMAKE_SOURCE_DIR}/external/winfsp"
        )
    endif()

    # Find WinFSP include directory
    find_path(WINFSP_INCLUDE_DIR
        NAMES fuse3/fuse.h fuse/fuse.h
        PATHS ${WINFSP_SEARCH_PATHS}
        PATH_SUFFIXES inc include
    )

    # Find WinFSP library
    if(CMAKE_SYSTEM_PROCESSOR STREQUAL "ARM64")
        set(WINFSP_LIB_NAME "winfsp-a64")
        set(WINFSP_LIB_SUFFIX "lib")
    elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(WINFSP_LIB_NAME "winfsp-x64")
        set(WINFSP_LIB_SUFFIX "lib")
    else()
        set(WINFSP_LIB_NAME "winfsp-x86")
        set(WINFSP_LIB_SUFFIX "lib")
    endif()

    find_library(WINFSP_LIBRARY
        NAMES ${WINFSP_LIB_NAME}
        PATHS ${WINFSP_SEARCH_PATHS}
        PATH_SUFFIXES ${WINFSP_LIB_SUFFIX}
    )

    if(NOT WINFSP_INCLUDE_DIR OR NOT WINFSP_LIBRARY)
        message(STATUS "sacd-vfs: WinFSP not found")
        message(STATUS "  Searched in: ${WINFSP_SEARCH_PATHS}")
        message(STATUS "  Install WinFSP from https://winfsp.dev/ or set WINFSP_PATH")
        message(STATUS "  Skipping sacd-vfs build")
        return()
    endif()

    message(STATUS "sacd-vfs: Found WinFSP")
    message(STATUS "  Include: ${WINFSP_INCLUDE_DIR}")
    message(STATUS "  Library: ${WINFSP_LIBRARY}")

    set(FUSE_INCLUDE_DIRS "${WINFSP_INCLUDE_DIR}")
    set(FUSE_LIBRARIES "${WINFSP_LIBRARY}")
    set(FUSE_COMPILE_OPTIONS "")

else()
    # Unix: Use native libfuse3 (or macFUSE on macOS)
    if(APPLE)
        message(STATUS "sacd-vfs: Configuring for macOS (macFUSE)")
    else()
        message(STATUS "sacd-vfs: Configuring for Unix (libfuse3)")
    endif()

    # Option to use installed FUSE vs fetched source (headers only)
    option(FUSE_USE_INSTALLED "Use installed libfuse3 instead of fetching from GitHub" ON)

    # The name of the shared library differs between releases of a distribution
    option(FUSE_STATIC "Link the installed libfuse3 statically" OFF)

    if(FUSE_USE_INSTALLED)
        # Use system-installed FUSE (recommended)
        set(FUSE3_FOUND FALSE)

        # Try pkg-config first
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(FUSE3 fuse3)
            if(NOT FUSE3_FOUND AND APPLE)
                set(ENV{PKG_CONFIG_PATH} "$ENV{PKG_CONFIG_PATH}:/usr/local/lib/pkgconfig:/opt/homebrew/lib/pkgconfig")
                pkg_check_modules(FUSE3 fuse)
            endif()
        endif()

        # macOS fallback: detect macFUSE directly without pkg-config
        if(NOT FUSE3_FOUND AND APPLE)
            find_path(_macfuse_inc NAMES fuse3/fuse.h
                PATHS /usr/local/include /opt/homebrew/include
                NO_DEFAULT_PATH
            )
            find_library(_macfuse_lib NAMES fuse3
                PATHS /usr/local/lib /opt/homebrew/lib
                NO_DEFAULT_PATH
            )
            if(_macfuse_inc AND _macfuse_lib)
                set(FUSE3_FOUND TRUE)
                set(FUSE3_INCLUDE_DIRS "${_macfuse_inc}")
                set(FUSE3_LIBRARIES "${_macfuse_lib}")
                set(FUSE3_CFLAGS_OTHER "-D_FILE_OFFSET_BITS=64")
            endif()
        endif()

        if(NOT FUSE3_FOUND)
            message(STATUS "sacd-vfs: FUSE library not found")
            if(APPLE)
                message(STATUS "  Install macFUSE from https://osxfuse.github.io/")
                message(STATUS "  Or install FUSE-T: brew install fuse-t")
            else()
                message(STATUS "  Install with: sudo apt install libfuse3-dev (Debian/Ubuntu)")
                message(STATUS "                sudo dnf install fuse3-devel (Fedora)")
            endif()
            message(STATUS "  Or use -DFUSE_USE_INSTALLED=OFF to fetch headers from GitHub")
            message(STATUS "  Skipping sacd-vfs build")
            return()
        endif()

        if(FUSE_STATIC)
            find_library(FUSE3_STATIC_LIBRARY libfuse3.a REQUIRED)
            set(FUSE3_LIBRARIES ${FUSE3_STATIC_LIBRARY} pthread dl rt)
        endif()

        message(STATUS "sacd-vfs: Using installed FUSE")
        message(STATUS "  Include: ${FUSE3_INCLUDE_DIRS}")
        message(STATUS "  Library: ${FUSE3_LIBRARIES}")

        set(FUSE_INCLUDE_DIRS ${FUSE3_INCLUDE_DIRS})
        set(FUSE_LIBRARIES ${FUSE3_LIBRARIES})
        set(FUSE_COMPILE_OPTIONS ${FUSE3_CFLAGS_OTHER})

    else()
        # Fetch libfuse from GitHub for headers
        include(FetchContent)

        message(STATUS "sacd-vfs: Fetching libfuse from GitHub (headers only)...")
        message(STATUS "  NOTE: Runtime still requires system-installed libfuse3!")

        FetchContent_Declare(
            libfuse
            GIT_REPOSITORY https://github.com/libfuse/libfuse.git
            GIT_TAG        fuse-3.16.2
            GIT_SHALLOW    TRUE
            GIT_PROGRESS   TRUE
        )

        FetchContent_MakeAvailable(libfuse)

        set(FUSE_INCLUDE_DIRS "${libfuse_SOURCE_DIR}/include")
        message(STATUS "sacd-vfs: libfuse headers at ${FUSE_INCLUDE_DIRS}")

        # Still need to link against system libfuse3
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(FUSE3_SYS fuse3 QUIET)
            if(FUSE3_SYS_FOUND)
                set(FUSE_LIBRARIES ${FUSE3_SYS_LIBRARIES})
                set(FUSE_COMPILE_OPTIONS ${FUSE3_SYS_CFLAGS_OTHER})
            else()
                message(WARNING "sacd-vfs: System libfuse3 not found. Binary will fail to link.")
                set(FUSE_LIBRARIES "fuse3")
                set(FUSE_COMPILE_OPTIONS "")
            endif()
        else()
            set(FUSE_LIBRARIES "fuse3")
            set(FUSE_COMPILE_OPTIONS "")
        endif()
    endif()
endif()

# =============================================================================
# Build Configuration
# =============================================================================

# Source files
set(SACD_VFS_SOURCES
    fuse_main.c
    fuse_ops.c
)

# Create executable
add_executable(sacd-vfs
    ${SACD_VFS_SOURCES}
)

# Include directories
target_include_directories(sacd-vfs
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${FUSE_INCLUDE_DIRS}
        ${CMAKE_SOURCE_DIR}/libs
)

# Compile definitions
target_compile_definitions(sacd-vfs
    PRIVATE
        FUSE_USE_VERSION=35
        _FILE_OFFSET_BITS=64
        SACD_NO_DLL
)
target_compile_options(sacd-vfs PRIVATE ${FUSE_COMPILE_OPTIONS})

# Platform-specific settings
if(WIN32)
    target_compile_definitions(sacd-vfs
        PRIVATE
            _CRT_SECURE_NO_WARNINGS
    )
    if(MSVC)
        # fuse_main.c loads WinFsp from the folder it is installed in
        target_link_options(sacd-vfs PRIVATE "/DELAYLOAD:${WINFSP_LIB_NAME}.dll")
        target_link_libraries(sacd-vfs PRIVATE delayimp)
    endif()
endif()

# Link libraries (statically linked via OBJECT libraries, not the full libdsd umbrella)
# OBJECT libraries don't propagate object files transitively (requires CMake 3.21+),
# so every OBJECT lib in the dependency chain must be listed explicitly.
# Dependency chain: libsacdvfs -> libsacd_lite, libdst -> sautil
# Uses libsacd_lite (compiled without PS3 drive) to keep sacd-vfs small and
# free of mbedtls/PS3 dependencies — it only reads ISO files.
target_link_libraries(sacd-vfs
    PRIVATE
        libsacdvfs libsacd_lite libdst sautil
        ${FUSE_LIBRARIES}
        # External deps of OBJECT libraries that don't propagate transitively
        dsdid3 sacdsidecar
)
target_compile_definitions(sacd-vfs PRIVATE SACD_NO_PS3DRIVE)
if(APPLE)
    target_link_libraries(sacd-vfs PRIVATE iconv)
endif()


# Compiler flags
if(FUSE_CFLAGS)
    target_compile_options(sacd-vfs
        PRIVATE
            ${FUSE_CFLAGS}
    )
endif()

# Set output directory
set_target_properties(sacd-vfs PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/bin/Debug
    RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/bin/Release
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${CMAKE_BINARY_DIR}/bin/RelWithDebInfo
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL ${CMAKE_BINARY_DIR}/bin/MinSizeRel
)

# =============================================================================
# Installation
# =============================================================================

# Linux has a package of its own for it, with a service
if(UNIX AND NOT APPLE)
    install(TARGETS sacd-vfs
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        COMPONENT sacd_vfs
    )
else()
    install(TARGETS sacd-vfs
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        COMPONENT dsd_clitools
    )
endif()

# =============================================================================
# Usage Information
# =============================================================================

message(STATUS "")
message(STATUS "sacd-vfs configuration:")
message(STATUS "  Platform: ${CMAKE_SYSTEM_NAME}")
if(WIN32)
    message(STATUS "  FUSE layer: WinFSP")
else()
    message(STATUS "  FUSE layer: libfuse3")
endif()
message(STATUS "  FUSE headers: ${FUSE_INCLUDE_DIRS}")
message(STATUS "  FUSE library: ${FUSE_LIBRARIES}")
message(STATUS "")

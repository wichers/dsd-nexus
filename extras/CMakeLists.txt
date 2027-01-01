# =============================================================================
# Extras - Optional tools and utilities (PFL 2.11)
# =============================================================================

# =============================================================================
# ps3drive-tool: PS3 BluRay Drive Utility
# =============================================================================
if(BUILD_PS3DRIVE)
    add_subdirectory(ps3-drive)
endif()

# =============================================================================
# SACD VFS Mount - Cross-platform FUSE adapter
# Uses libfuse3 on Linux/macOS and WinFSP FUSE layer on Windows
# =============================================================================
add_subdirectory(sacd-vfs)

# =============================================================================
# dsdctl: Unified DSD audio control utility
# Subcommands: convert, extract, info
# =============================================================================
add_subdirectory(dsdctl)

# =============================================================================
# Nexus Forge: Qt6 desktop program to play, convert and copy DSD audio
# Only built when these parts of Qt6 are available
# =============================================================================
find_package(Qt6 QUIET COMPONENTS Core Gui Widgets Svg Multimedia)
set(_missing "")
foreach(_part Widgets Svg Multimedia)
    if(NOT Qt6${_part}_FOUND)
        list(APPEND _missing "Qt6 ${_part}")
    endif()
endforeach()
if(UNIX AND NOT APPLE)
    # For devices that take DSD without conversion
    find_package(ALSA QUIET)
    find_package(Qt6 QUIET COMPONENTS DBus)
    if(NOT Qt6DBus_FOUND)
        list(APPEND _missing "Qt6 DBus")
    endif()
    if(NOT ALSA_FOUND)
        list(APPEND _missing "ALSA")
    endif()
endif()
if(_missing)
    list(JOIN _missing ", " _missing)
    message(STATUS "Not found: ${_missing} -- skipping nexus-forge")
else()
    # An installation of Qt without Multimedia can hide behind that of the system
    if(NOT Qt6Multimedia_VERSION VERSION_EQUAL Qt6Core_VERSION)
        message(FATAL_ERROR "Qt6 Multimedia is version ${Qt6Multimedia_VERSION}, but the rest of Qt is "
            "${Qt6Core_VERSION}. Install both from the same Qt, or set CMAKE_PREFIX_PATH to it.")
    endif()
    add_subdirectory(nexus-forge)
endif()

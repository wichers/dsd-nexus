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
# Nexus Forge: Qt6 desktop frontend for DSD audio conversion
# Only built when Qt6 is available
# =============================================================================
find_package(Qt6 QUIET COMPONENTS Core)
if(Qt6_FOUND)
    add_subdirectory(nexus-forge)
else()
    message(STATUS "Qt6 not found -- skipping nexus-forge")
endif()

# =============================================================================
# Nexus Player: plays SACD images, DSF and DSDIFF files
# Only built when these parts of Qt6 are available
# =============================================================================
find_package(Qt6 QUIET COMPONENTS Core Gui Multimedia Quick QuickControls2)
set(_has_dsd_output ON)
if(UNIX AND NOT APPLE)
    find_package(ALSA QUIET)
    find_package(Qt6 QUIET COMPONENTS DBus)
    if(NOT ALSA_FOUND OR NOT Qt6DBus_FOUND)
        set(_has_dsd_output OFF)
    endif()
endif()
if(NOT _has_dsd_output)
    message(STATUS "ALSA or Qt6 DBus not found -- skipping nexus-player")
elseif(Qt6Multimedia_FOUND AND Qt6Quick_FOUND AND Qt6QuickControls2_FOUND)
    # The installers have one set of Qt libraries for both applications
    foreach(_module Multimedia Quick QuickControls2)
        if(NOT Qt6${_module}_VERSION VERSION_EQUAL Qt6Core_VERSION)
            message(FATAL_ERROR "Qt6 ${_module} is version ${Qt6${_module}_VERSION}, but Nexus Forge uses "
                "${Qt6Core_VERSION}. Install both from the same Qt, or set CMAKE_PREFIX_PATH to it.")
        endif()
    endforeach()
    add_subdirectory(nexus-player)
else()
    message(STATUS "Qt6 Multimedia or Quick not found -- skipping nexus-player")
endif()

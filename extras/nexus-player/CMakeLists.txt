# =============================================================================
# Nexus Player: plays SACD images, DSF and DSDIFF files
# =============================================================================
cmake_minimum_required(VERSION 3.20)
project(nexus-player VERSION ${CMAKE_PROJECT_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

# LGPL compliance: Qt6 must be dynamically linked
get_target_property(_qt_type Qt6::Core TYPE)
if(_qt_type STREQUAL "STATIC_LIBRARY")
    message(FATAL_ERROR "Static Qt6 detected. nexus-player requires shared Qt6 for LGPL compliance.")
endif()

# Playing audio and the widgets for it. Nexus Forge uses this too.
add_library(nexus-playback STATIC
    player/album.cpp
    player/audiooutput.cpp
    player/audioqueue.cpp
    player/channels.cpp
    player/decoder.cpp
    player/dsddevice.cpp
    player/dsdfeed.cpp
    player/player.cpp
    player/sounddevices.cpp
    player/source.cpp
    widgets/coverview.cpp
    widgets/jumpslider.cpp
    widgets/soundmenus.cpp
)
target_include_directories(nexus-playback PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(nexus-playback PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::Multimedia
    Qt6::Widgets
    libdsd
)

# Interface of the system to sound devices that take DSD without conversion
if(WIN32)
    target_sources(nexus-playback PRIVATE player/asiodevice.cpp player/wasapidevice.cpp)
    target_link_libraries(nexus-playback PUBLIC avrt ole32)
elseif(APPLE)
    target_sources(nexus-playback PRIVATE player/coreaudiodevice.cpp)
    target_link_libraries(nexus-playback PUBLIC "-framework CoreAudio" "-framework CoreFoundation")
else()
    target_sources(nexus-playback PRIVATE player/alsadevice.cpp player/devicereservation.cpp)
    target_link_libraries(nexus-playback PUBLIC ALSA::ALSA Qt6::DBus)
endif()

# Everything else except main() and the resources, for the program and its tests
add_library(nexus-player-objects OBJECT
    ui/formatting.cpp
    ui/icons.cpp
    ui/playercontroller.cpp
    ui/playerwindow.cpp
    ui/trackdelegate.cpp
    ui/trackmodel.cpp
    ui/widgets.cpp
)
target_link_libraries(nexus-player-objects PUBLIC nexus-playback)

add_executable(nexus-player main.cpp resources.qrc)
target_link_libraries(nexus-player PRIVATE nexus-player-objects)

configure_version_header(
    TARGET      nexus-player-objects
    PREFIX      NEXUS_PLAYER_
    GUARD       NEXUS_PLAYER_VERSION_H
    PRODUCT     "Nexus Player"
    VERSION     ${PROJECT_VERSION}
    OUTPUT_DIR  ${CMAKE_CURRENT_BINARY_DIR}/nexus-player
)

# Both programs have the same icon
set(_icons "${CMAKE_CURRENT_SOURCE_DIR}/../nexus-forge/icons")

if(WIN32)
    target_sources(nexus-player PRIVATE nexus-player.rc)
    # No console window for release builds
    set_target_properties(nexus-player PROPERTIES WIN32_EXECUTABLE $<CONFIG:Release>)
elseif(APPLE)
    set(_icon "${_icons}/appicon.icns")
    set_source_files_properties("${_icon}" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    target_sources(nexus-player PRIVATE "${_icon}")
    set_target_properties(nexus-player PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "Nexus Player"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.nexusplayer.app"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_ICON_FILE "appicon.icns"
        # As for nexus-forge: macdeployqt rewrites the paths of the frameworks
        INSTALL_RPATH "@executable_path/../Frameworks"
        BUILD_WITH_INSTALL_RPATH FALSE
    )
endif()

# Next to the shared library, so that Windows finds it
set_target_properties(nexus-player PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/bin/Debug
    RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/bin/Release
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${CMAKE_BINARY_DIR}/bin/RelWithDebInfo
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL ${CMAKE_BINARY_DIR}/bin/MinSizeRel
)

# =============================================================================
# Installation
# =============================================================================

if(APPLE)
    install(TARGETS nexus-player BUNDLE DESTINATION "." COMPONENT dsd_application)
elseif(WIN32)
    install(TARGETS nexus-player RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT dsd_application)
else()
    # A package of its own, because it needs more of Qt than nexus-forge
    install(TARGETS nexus-player RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT dsd_player)
    install(FILES "${CMAKE_SOURCE_DIR}/packaging/linux/nexus-player.desktop"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications
        COMPONENT dsd_player
    )
    foreach(_size 16x16 32x32 64x64 128x128)
        install(FILES "${_icons}/nexus_forge_${_size}.png"
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${_size}/apps
            RENAME nexus-player.png
            COMPONENT dsd_player
        )
    endforeach()
endif()

if(WIN32 OR APPLE)
    # In the Linux package, the copyright file has this licence
    install(FILES LICENSE.QtAVPlayer
        DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/nexus-player
        COMPONENT dsd_application
    )
endif()

# =============================================================================
# Qt runtime for the installers
# =============================================================================

get_target_property(_qmake_path Qt6::qmake IMPORTED_LOCATION)
get_filename_component(_qt_bin_dir "${_qmake_path}" DIRECTORY)

if(WIN32)
    find_program(WINDEPLOYQT_EXECUTABLE windeployqt HINTS "${_qt_bin_dir}" NO_DEFAULT_PATH)
    if(WINDEPLOYQT_EXECUTABLE)
        # Adds to the folder that nexus-forge empties, fills and installs
        add_dependencies(nexus-player nexus-forge)
        add_custom_command(TARGET nexus-player POST_BUILD
            COMMAND "${WINDEPLOYQT_EXECUTABLE}"
                --dir "${CMAKE_BINARY_DIR}/qt_deploy"
                --no-translations
                --no-compiler-runtime
                --no-system-d3d-compiler
                --no-system-dxc-compiler
                --no-opengl-sw
                --exclude-plugins ffmpegmediaplugin
                $<TARGET_FILE:nexus-player>
            COMMENT "Running windeployqt for nexus-player..."
            VERBATIM
        )
    endif()
elseif(APPLE)
    find_program(MACDEPLOYQT_EXECUTABLE macdeployqt HINTS "${_qt_bin_dir}" NO_DEFAULT_PATH)
    if(MACDEPLOYQT_EXECUTABLE)
        add_custom_command(TARGET nexus-player POST_BUILD
            COMMAND "${MACDEPLOYQT_EXECUTABLE}"
                "$<TARGET_BUNDLE_DIR:nexus-player>"
                -always-overwrite
            # It has no option to leave out the plugin for media files, which brings FFmpeg
            COMMAND /bin/sh -c "cd \"$1/Contents\" && rm -rf PlugIns/multimedia Frameworks/libav* Frameworks/libsw*"
                sh "$<TARGET_BUNDLE_DIR:nexus-player>"
            COMMENT "Running macdeployqt for nexus-player..."
            VERBATIM
        )
    endif()
endif()

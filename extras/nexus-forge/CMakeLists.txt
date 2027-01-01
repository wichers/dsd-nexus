cmake_minimum_required(VERSION 3.20)
project(nexus-forge VERSION ${CMAKE_PROJECT_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

# LGPL compliance: Qt6 must be dynamically linked
get_target_property(_qt_type Qt6::Core TYPE)
if(_qt_type STREQUAL "STATIC_LIBRARY")
    message(FATAL_ERROR "Static Qt6 detected. nexus-forge requires shared Qt6 for LGPL compliance.")
endif()

# Sources organized by category
set(NEXUS_PIPELINE_SOURCES
    pipeline/album.cpp
    pipeline/albumfolder.cpp
    pipeline/conversionqueue.cpp
    pipeline/disccopier.cpp
    pipeline/disccopy.cpp
    pipeline/discinfo.cpp
    pipeline/disclibrary.cpp
    pipeline/discplayer.cpp
    pipeline/discsource.cpp
    pipeline/dsdconverter.cpp
    pipeline/dsdpipeparameters.cpp
    pipeline/dsdworker.cpp
    pipeline/extractworker.cpp
    pipeline/outputsettings.cpp
    pipeline/progressstats.cpp
    pipeline/session.cpp
)
if(BUILD_PS3DRIVE)
    list(APPEND NEXUS_PIPELINE_SOURCES pipeline/ps3driveworker.cpp)
endif()

set(NEXUS_PLAYER_SOURCES
    player/audiooutput.cpp
    player/audioqueue.cpp
    player/channels.cpp
    player/decoder.cpp
    player/dsddevice.cpp
    player/dsdfeed.cpp
    player/player.cpp
    player/sounddevices.cpp
    player/source.cpp
)
# Interface of the system to sound devices that take DSD without conversion
if(WIN32)
    list(APPEND NEXUS_PLAYER_SOURCES player/asiodevice.cpp player/wasapidevice.cpp)
elseif(APPLE)
    list(APPEND NEXUS_PLAYER_SOURCES player/coreaudiodevice.cpp)
else()
    list(APPEND NEXUS_PLAYER_SOURCES player/alsadevice.cpp player/devicereservation.cpp)
endif()

set(NEXUS_UI_SOURCES
    ui/aboutdialog.cpp
    ui/albumcover.cpp
    ui/albumpage.cpp
    ui/convertstrip.cpp
    ui/copydialog.cpp
    ui/coverview.cpp
    ui/discspage.cpp
    ui/emptypage.cpp
    ui/entrylooks.cpp
    ui/fold.cpp
    ui/fusionstyle.cpp
    ui/iconlabel.cpp
    ui/icons.cpp
    ui/jumpslider.cpp
    ui/mainwindow.cpp
    ui/outputdialog.cpp
    ui/outputoptionswidget.cpp
    ui/playerbar.cpp
    ui/primarybutton.cpp
    ui/queuepage.cpp
    ui/selectionpage.cpp
    ui/sidebar.cpp
    ui/slimbar.cpp
    ui/soundmenus.cpp
    ui/tableparts.cpp
    ui/taskdetails.cpp
    ui/textblock.cpp
    ui/textline.cpp
    ui/tones.cpp
    ui/tracktable.cpp
)
if(BUILD_PS3DRIVE)
    list(APPEND NEXUS_UI_SOURCES ui/opendiscdialog.cpp)
endif()

set(NEXUS_SERVICES_SOURCES
    services/applog.cpp
    services/formatting.cpp
    services/notifier.cpp
)

set(NEXUS_RESOURCES
    resources.qrc
)

if(WIN32)
    set(NEXUS_RC appicon.rc)
endif()

# Everything except main() and the resources, for the program and its tests.
# With Visual Studio, not every version of CMake can pass on the resources of an object library.
add_library(nexus-forge-objects OBJECT
    ${NEXUS_PIPELINE_SOURCES}
    ${NEXUS_PLAYER_SOURCES}
    ${NEXUS_UI_SOURCES}
    ${NEXUS_SERVICES_SOURCES}
)

target_include_directories(nexus-forge-objects PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

add_executable(nexus-forge
    main.cpp
    ${NEXUS_RESOURCES}
    ${NEXUS_RC}
)
target_link_libraries(nexus-forge PRIVATE nexus-forge-objects)

target_link_libraries(nexus-forge-objects PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::Multimedia
    Qt6::Svg
    Qt6::Widgets
    libdsd
)

if(WIN32)
    target_link_libraries(nexus-forge-objects PUBLIC avrt ole32)
    # Set WIN32_EXECUTABLE for release builds (no console window)
    set_target_properties(nexus-forge PROPERTIES WIN32_EXECUTABLE $<CONFIG:Release>)
elseif(APPLE)
    target_link_libraries(nexus-forge-objects PUBLIC "-framework CoreAudio" "-framework CoreFoundation")
    set_target_properties(nexus-forge PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "Nexus Forge"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.nexusforge.app"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_ICON_FILE "appicon.icns"
        # Use @rpath-relative linking; macdeployqt rewrites rpaths when
        # bundling frameworks so CPack install_name_tool won't find stale paths.
        INSTALL_RPATH "@executable_path/../Frameworks"
        BUILD_WITH_INSTALL_RPATH FALSE
    )
    # Copy .icns into the bundle's Resources directory
    set(_icns_file "${CMAKE_CURRENT_SOURCE_DIR}/icons/appicon.icns")
    if(EXISTS "${_icns_file}")
        set_source_files_properties("${_icns_file}" PROPERTIES
            MACOSX_PACKAGE_LOCATION "Resources")
        target_sources(nexus-forge PRIVATE "${_icns_file}")
    endif()
else()
    target_link_libraries(nexus-forge-objects PUBLIC ALSA::ALSA Qt6::DBus)
endif()

# Version configuration
configure_version_header(
    TARGET      nexus-forge-objects
    PREFIX      NEXUS_FORGE_
    GUARD       NEXUS_FORGE_VERSION_H
    PRODUCT     "Nexus Forge"
    VERSION     ${PROJECT_VERSION}
    OUTPUT_DIR  ${CMAKE_CURRENT_BINARY_DIR}/nexus-forge
)

target_compile_definitions(nexus-forge-objects PUBLIC
    APP_NAME="Nexus Forge"
    APP_ORGANIZATION="nexus-forge"
)
if(NOT BUILD_PS3DRIVE)
    target_compile_definitions(nexus-forge-objects PUBLIC SACD_NO_PS3DRIVE)
endif()

# Output alongside dsd.dll so the executable can find the DLL at runtime
set_target_properties(nexus-forge PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/bin/Debug
    RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/bin/Release
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${CMAKE_BINARY_DIR}/bin/RelWithDebInfo
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL ${CMAKE_BINARY_DIR}/bin/MinSizeRel
)

# =============================================================================
# Installation
# =============================================================================

if(APPLE)
    install(TARGETS nexus-forge
        BUNDLE DESTINATION "."
        COMPONENT dsd_application
    )
else()
    install(TARGETS nexus-forge
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        COMPONENT dsd_application
    )
endif()

if(UNIX AND NOT APPLE)
    install(FILES "${CMAKE_SOURCE_DIR}/packaging/linux/nexus-forge.desktop"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications
        COMPONENT dsd_application
    )
    foreach(_size 16x16 32x32 64x64 128x128)
        install(FILES icons/nexus_forge_${_size}.png
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${_size}/apps
            RENAME nexus-forge.png
            COMPONENT dsd_application
        )
    endforeach()
endif()

if(WIN32 OR APPLE)
    # In the Linux package, the copyright file has these licences
    install(FILES LICENSE.QtAVPlayer
        DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/nexus-forge
        COMPONENT dsd_application
    )
    install(FILES icons/lucide/LICENSE
        DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/nexus-forge
        RENAME LICENSE.Lucide
        COMPONENT dsd_application
    )
endif()

# =============================================================================
# Qt deploy: Collect Qt runtime frameworks/DLLs and plugins for packaging
# =============================================================================

# Locate Qt tools directory
get_target_property(_qmake_path Qt6::qmake IMPORTED_LOCATION)
get_filename_component(_qt_bin_dir "${_qmake_path}" DIRECTORY)

if(WIN32)
    find_program(WINDEPLOYQT_EXECUTABLE windeployqt HINTS "${_qt_bin_dir}" NO_DEFAULT_PATH)

    if(WINDEPLOYQT_EXECUTABLE)
        set(_qt_deploy_dir "${CMAKE_BINARY_DIR}/qt_deploy")

        # Run windeployqt after building nexus-forge to stage Qt DLLs
        add_custom_command(TARGET nexus-forge POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E remove_directory "${_qt_deploy_dir}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${_qt_deploy_dir}"
            COMMAND "${WINDEPLOYQT_EXECUTABLE}"
                --dir "${_qt_deploy_dir}"
                --no-translations
                --no-compiler-runtime
                --no-system-d3d-compiler
                --no-system-dxc-compiler
                --no-opengl-sw
                --exclude-plugins ffmpegmediaplugin
                $<TARGET_FILE:nexus-forge>
            COMMENT "Running windeployqt to collect Qt6 runtime files..."
            VERBATIM
        )

        # Include the staged Qt runtime files in the installer
        install(DIRECTORY "${_qt_deploy_dir}/"
            DESTINATION ${CMAKE_INSTALL_BINDIR}
            COMPONENT dsd_application
        )
    else()
        message(WARNING "windeployqt not found -- Qt runtime DLLs will not be bundled in the installer")
    endif()

elseif(APPLE)
    find_program(MACDEPLOYQT_EXECUTABLE macdeployqt HINTS "${_qt_bin_dir}" NO_DEFAULT_PATH)

    if(MACDEPLOYQT_EXECUTABLE)
        # Run macdeployqt after building to embed Qt frameworks into the .app bundle
        add_custom_command(TARGET nexus-forge POST_BUILD
            COMMAND "${MACDEPLOYQT_EXECUTABLE}"
                "$<TARGET_BUNDLE_DIR:nexus-forge>"
                -always-overwrite
            # It has no option to leave out the plugin for media files, which brings FFmpeg
            COMMAND /bin/sh -c "cd \"$1/Contents\" && rm -rf PlugIns/multimedia Frameworks/libav* Frameworks/libsw*"
                sh "$<TARGET_BUNDLE_DIR:nexus-forge>"
            COMMENT "Running macdeployqt to embed Qt frameworks into app bundle..."
            VERBATIM
        )
    else()
        message(WARNING "macdeployqt not found -- Qt frameworks will not be bundled in the app")
    endif()
endif()

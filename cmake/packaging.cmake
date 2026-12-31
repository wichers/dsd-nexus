# =============================================================================
# CPack packaging configuration
# =============================================================================
#
# Usage:
#   cmake --build build --config Release
#   cd build && cpack -C Release
#
# Windows: needs Inno Setup 6.3 and CMake 3.27, or later versions.
# macOS:   the installer needs the Qt Installer Framework (IFW). Set CPACK_IFW_ROOT
#          or add its bin/ directory to PATH.
# =============================================================================

# -- CPack metadata -----------------------------------------------------------

set(CPACK_PACKAGE_NAME "dsd-nexus")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_VENDOR "DSD Nexus")
if(WIN32 OR APPLE)
    # Linux packages have their own, which this would be put in front of
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "DSD Audio Toolkit - Convert, extract, and manage DSD audio")
endif()
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/wichers/dsd-nexus")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSE")

# -- Generator selection & component list -------------------------------------

# Use -DSACD_VFS_ONLY=ON to package just sacd-vfs (for standalone .deb/.rpm)
if(CPACK_SACD_VFS_ONLY OR SACD_VFS_ONLY)
    set(CPACK_COMPONENTS_ALL sacd_vfs)
elseif(WIN32 OR APPLE)
    set(CPACK_COMPONENTS_ALL dsd_application dsd_clitools dsd_development)
else()
    set(CPACK_COMPONENTS_ALL dsd_library dsd_development)
    if(TARGET dsdctl)
        list(APPEND CPACK_COMPONENTS_ALL dsd_clitools)
    endif()
    if(TARGET nexus-forge)
        list(APPEND CPACK_COMPONENTS_ALL dsd_application)
    endif()
    if(TARGET nexus-player)
        list(APPEND CPACK_COMPONENTS_ALL dsd_player)
    endif()
    if(TARGET sacd-vfs)
        list(APPEND CPACK_COMPONENTS_ALL sacd_vfs)
    endif()
endif()

# Enable per-component packaging so each component gets its own .deb/.rpm
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_RPM_COMPONENT_INSTALL ON)

if(WIN32)
    set(CPACK_GENERATOR "INNOSETUP")
elseif(APPLE)
    set(CPACK_GENERATOR "IFW;DragNDrop;TGZ")
else()
    set(CPACK_GENERATOR "DEB;RPM;TGZ")
endif()

# -- Installer output filename ------------------------------------------------

if(WIN32)
    if(CMAKE_SYSTEM_PROCESSOR STREQUAL "ARM64")
        set(_arch "win-arm64")
        set(CPACK_INNOSETUP_ARCHITECTURE "arm64")
    elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(_arch "win64")
        set(CPACK_INNOSETUP_ARCHITECTURE "x64")
        # Also on Arm64, which runs x64 programs
        set(CPACK_INNOSETUP_SETUP_ArchitecturesAllowed "x64compatible")
        set(CPACK_INNOSETUP_SETUP_ArchitecturesInstallIn64BitMode "x64compatible")
    else()
        set(_arch "win32")
        set(CPACK_INNOSETUP_ARCHITECTURE "x86")
    endif()
    set(CPACK_PACKAGE_FILE_NAME "${CPACK_PACKAGE_NAME}-${CPACK_PACKAGE_VERSION}-${_arch}-setup")
elseif(APPLE)
    # Detect architecture for installer filename
    if(CMAKE_OSX_ARCHITECTURES MATCHES "arm64" AND CMAKE_OSX_ARCHITECTURES MATCHES "x86_64")
        set(_mac_arch "universal")
    elseif(CMAKE_OSX_ARCHITECTURES STREQUAL "x86_64")
        set(_mac_arch "x86_64")
    elseif(CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
        set(_mac_arch "arm64")
    else()
        # No explicit arch set: use the host architecture
        execute_process(COMMAND uname -m OUTPUT_VARIABLE _mac_arch OUTPUT_STRIP_TRAILING_WHITESPACE)
    endif()
    set(CPACK_PACKAGE_FILE_NAME "${CPACK_PACKAGE_NAME}-${CPACK_PACKAGE_VERSION}-macos-${_mac_arch}-setup")
endif()

# -- Inno Setup configuration (Windows) ---------------------------------------

if(WIN32)
    set(CPACK_PACKAGE_INSTALL_DIRECTORY "DSD Nexus")
    # Setup finds the installation to update by this name, so it must stay the same
    set(CPACK_PACKAGE_INSTALL_REGISTRY_KEY "DSD Nexus")
    set(CPACK_INNOSETUP_SETUP_AppName "DSD Nexus")
    set(CPACK_INNOSETUP_SETUP_UninstallDisplayName "DSD Nexus")

    # Setup asks whether to install for the user or for everyone; an update does not ask
    set(CPACK_INNOSETUP_SETUP_PrivilegesRequired "lowest")
    set(CPACK_INNOSETUP_SETUP_PrivilegesRequiredOverridesAllowed "dialog")
    set(CPACK_INNOSETUP_SETUP_DisableDirPage "auto")

    set(CPACK_INNOSETUP_USE_MODERN_WIZARD ON)
    set(CPACK_INNOSETUP_PROGRAM_MENU_FOLDER ".")
    set(CPACK_INNOSETUP_CODE_FILES "${CMAKE_SOURCE_DIR}/packaging/windows/setup.pas")
    if(TARGET nexus-forge)
        set(CPACK_INNOSETUP_ICON_FILE "${CMAKE_SOURCE_DIR}/extras/nexus-forge/icons/appicon.ico")
        set(CPACK_INNOSETUP_SETUP_UninstallDisplayIcon "{app}\\\\${CMAKE_INSTALL_BINDIR}\\\\nexus-forge.exe")
        set(CPACK_PACKAGE_EXECUTABLES "nexus-forge" "Nexus Forge")
        set(CPACK_CREATE_DESKTOP_LINKS "nexus-forge")
        set(CPACK_INNOSETUP_RUN_EXECUTABLES "nexus-forge")
    endif()
    if(TARGET nexus-player)
        list(APPEND CPACK_PACKAGE_EXECUTABLES "nexus-player" "Nexus Player")
    endif()

    # Installing the runtime for the whole system needs administrator rights
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION "${CMAKE_INSTALL_BINDIR}")
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT dsd_application)
    include(InstallRequiredSystemLibraries)
endif()

# -- IFW-specific configuration (macOS) ---------------------------------------

set(CPACK_IFW_PACKAGE_TITLE "DSD Nexus ${PROJECT_VERSION}")
set(CPACK_IFW_PACKAGE_NAME "DSD Nexus")
set(CPACK_IFW_PACKAGE_PUBLISHER "DSD Nexus")
set(CPACK_IFW_PACKAGE_WIZARD_STYLE "Modern")
set(CPACK_IFW_PACKAGE_MAINTENANCE_TOOL_NAME "maintenancetool")

# Installer icon
if(APPLE AND EXISTS "${CMAKE_SOURCE_DIR}/extras/nexus-forge/icons/appicon.icns")
    set(CPACK_IFW_PACKAGE_ICON "${CMAKE_SOURCE_DIR}/extras/nexus-forge/icons/appicon.icns")
endif()

# Default install location
if(APPLE)
    set(CPACK_IFW_TARGET_DIRECTORY "@ApplicationsDir@/DSD Nexus")
else()
    set(CPACK_IFW_TARGET_DIRECTORY "@HomeDir@/nexus-forge")
endif()

# =============================================================================
# Linux packaging: DEB / RPM
#
#   dsd_library      libdsd             shared by the programs
#   dsd_application  nexus-forge
#   dsd_player       nexus-player
#   dsd_clitools     dsd-nexus-tools    dsdctl, ps3drive-tool
#   dsd_development  libdsd-dev(el)
#   sacd_vfs         sacd-vfs           independent of the others
# =============================================================================
# NOTE: All CPACK_* variables MUST be set before include(CPack) below,
# otherwise they won't be written to CPackConfig.cmake.

if(UNIX AND NOT APPLE)
    # -- Output filename -------------------------------------------------------

    execute_process(COMMAND dpkg --print-architecture
        OUTPUT_VARIABLE _deb_arch OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
    if(NOT _deb_arch)
        set(_deb_arch "amd64")
    endif()
    if(SACD_VFS_ONLY)
        set(CPACK_PACKAGE_FILE_NAME "sacd-vfs-${CPACK_PACKAGE_VERSION}-${_deb_arch}")
    else()
        set(CPACK_PACKAGE_FILE_NAME "${CPACK_PACKAGE_NAME}-${CPACK_PACKAGE_VERSION}-${_deb_arch}")
    endif()

    # -- Library, application, tools and headers -------------------------------

    function(linux_package component deb_name rpm_name license description)
        string(TOUPPER "${component}" _c)
        set(CPACK_DEBIAN_${_c}_PACKAGE_NAME "${deb_name}" PARENT_SCOPE)
        set(CPACK_DEBIAN_${_c}_FILE_NAME
            "${deb_name}-${CPACK_PACKAGE_VERSION}-${_deb_arch}.deb" PARENT_SCOPE)
        set(CPACK_DEBIAN_${_c}_DESCRIPTION "${description}" PARENT_SCOPE)
        set(CPACK_RPM_${_c}_PACKAGE_NAME "${rpm_name}" PARENT_SCOPE)
        set(CPACK_RPM_${_c}_PACKAGE_SUMMARY "${description}" PARENT_SCOPE)
        set(CPACK_RPM_${_c}_PACKAGE_DESCRIPTION "${description}" PARENT_SCOPE)
        set(CPACK_RPM_${_c}_PACKAGE_LICENSE "${license}" PARENT_SCOPE)
        set(_copyright ${deb_name}-copyright)
        if(NOT EXISTS "${CMAKE_SOURCE_DIR}/packaging/linux/${_copyright}")
            set(_copyright copyright)
        endif()
        install(FILES "${CMAKE_SOURCE_DIR}/packaging/linux/${_copyright}"
            DESTINATION share/doc/${deb_name}
            RENAME copyright
            COMPONENT ${component})
    endfunction()

    linux_package(dsd_library libdsd libdsd LGPL-2.1-or-later
        "Library for DSD audio and SACD images")
    linux_package(dsd_application nexus-forge nexus-forge GPL-3.0-or-later
        "Desktop application for DSD audio conversion and SACD extraction")
    linux_package(dsd_player nexus-player nexus-player LGPL-2.1-or-later
        "Player for SACD images, DSF and DSDIFF files")
    linux_package(dsd_clitools dsd-nexus-tools dsd-nexus-tools LGPL-2.1-or-later
        "Command-line tools for DSD audio, SACD images and PS3 drives")
    linux_package(dsd_development libdsd-dev libdsd-devel LGPL-2.1-or-later
        "Development files for libdsd")

    # The library has no stable ABI, so everything needs the version it was built with
    foreach(_c DSD_APPLICATION DSD_PLAYER DSD_CLITOOLS DSD_DEVELOPMENT)
        set(CPACK_DEBIAN_${_c}_PACKAGE_DEPENDS "libdsd (= ${CPACK_PACKAGE_VERSION})")
        set(CPACK_RPM_${_c}_PACKAGE_REQUIRES "libdsd = ${CPACK_PACKAGE_VERSION}")
    endforeach()

    # Nothing links to the plugin that draws the icons
    string(APPEND CPACK_DEBIAN_DSD_APPLICATION_PACKAGE_DEPENDS ", qt6-svg-plugins | libqt6svg6")
    string(APPEND CPACK_RPM_DSD_APPLICATION_PACKAGE_REQUIRES ", qt6-qtsvg")
    # Nor to the QML modules that main.qml imports, and those that they import themselves
    foreach(_module qtqml-workerscript qtquick qtquick-controls qtquick-dialogs qtquick-layouts
            qtquick-shapes qtquick-templates qtquick-window qt-labs-folderlistmodel)
        string(APPEND CPACK_DEBIAN_DSD_PLAYER_PACKAGE_DEPENDS ", qml6-module-${_module}")
    endforeach()
    string(APPEND CPACK_RPM_DSD_PLAYER_PACKAGE_REQUIRES ", qt6-qtdeclarative")

    set(CPACK_DEBIAN_DSD_APPLICATION_PACKAGE_SECTION "sound")
    set(CPACK_DEBIAN_DSD_PLAYER_PACKAGE_SECTION "sound")
    set(CPACK_DEBIAN_DSD_CLITOOLS_PACKAGE_SECTION "sound")
    set(CPACK_DEBIAN_DSD_LIBRARY_PACKAGE_SECTION "libs")
    set(CPACK_DEBIAN_DSD_DEVELOPMENT_PACKAGE_SECTION "libdevel")
    foreach(_c DSD_LIBRARY DSD_APPLICATION DSD_PLAYER DSD_CLITOOLS)
        set(CPACK_DEBIAN_${_c}_PACKAGE_SHLIBDEPS ON)
    endforeach()
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS_PRIVATE_DIRS "${CMAKE_BINARY_DIR}/lib/Release")

    # Directories that belong to other packages
    set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
        /usr/lib/systemd /usr/lib/systemd/system
        /usr/share/applications /usr/share/icons /usr/share/icons/hicolor)
    foreach(_size 16x16 32x32 64x64 128x128)
        list(APPEND CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
            /usr/share/icons/hicolor/${_size} /usr/share/icons/hicolor/${_size}/apps)
    endforeach()
    set(CPACK_RPM_FILE_NAME "RPM-DEFAULT")

    # -- sacd-vfs: DEB-specific configuration ----------------------------------
    # With CPACK_DEB_COMPONENT_INSTALL=ON, use SACD_VFS (uppercase component)
    # prefix for component-specific settings.

    set(CPACK_DEBIAN_SACD_VFS_PACKAGE_NAME "sacd-vfs")
    set(CPACK_DEBIAN_SACD_VFS_PACKAGE_DEPENDS "fuse3 (>= 3.10), debconf (>= 0.5) | debconf-2.0")
    set(CPACK_DEBIAN_SACD_VFS_PACKAGE_SHLIBDEPS ON)
    set(CPACK_DEBIAN_SACD_VFS_PACKAGE_SECTION "sound")
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Alexander Wichers <sander.wichers@gmail.com>")
    set(CPACK_DEBIAN_SACD_VFS_DESCRIPTION
        "SACD Virtual Filesystem - mount SACD ISOs as directories with DSF files\n Presents SACD ISO disc images as browseable directory trees containing\n standard DSF audio files. Useful for music servers like Roon.")
    set(CPACK_DEBIAN_SACD_VFS_FILE_NAME "sacd-vfs-${CPACK_PACKAGE_VERSION}-${_deb_arch}.deb")

    # Copy control files to build tree with correct Unix permissions
    # (source files may have 0777 from Windows/NTFS mounts)
    set(_deb_ctrl_dir "${CMAKE_BINARY_DIR}/deb-control")
    file(MAKE_DIRECTORY "${_deb_ctrl_dir}")
    foreach(_script config postinst prerm postrm)
        file(COPY "${CMAKE_SOURCE_DIR}/packaging/linux/deb/${_script}"
            DESTINATION "${_deb_ctrl_dir}"
            FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE
                             GROUP_READ GROUP_EXECUTE
                             WORLD_READ WORLD_EXECUTE)
    endforeach()
    foreach(_data conffiles templates)
        file(COPY "${CMAKE_SOURCE_DIR}/packaging/linux/deb/${_data}"
            DESTINATION "${_deb_ctrl_dir}"
            FILE_PERMISSIONS OWNER_READ OWNER_WRITE
                             GROUP_READ
                             WORLD_READ)
    endforeach()

    set(CPACK_DEBIAN_SACD_VFS_PACKAGE_CONTROL_EXTRA
        "${_deb_ctrl_dir}/conffiles"
        "${_deb_ctrl_dir}/templates"
        "${_deb_ctrl_dir}/config"
        "${_deb_ctrl_dir}/postinst"
        "${_deb_ctrl_dir}/prerm"
        "${_deb_ctrl_dir}/postrm")

    # -- sacd-vfs: RPM-specific configuration ----------------------------------

    set(CPACK_RPM_SACD_VFS_PACKAGE_NAME "sacd-vfs")
    set(CPACK_RPM_SACD_VFS_PACKAGE_REQUIRES "fuse3 >= 3.10")
    set(CPACK_RPM_SACD_VFS_PACKAGE_GROUP "Applications/Multimedia")
    set(CPACK_RPM_PACKAGE_LICENSE "LGPL-2.1-or-later")
    set(CPACK_RPM_SACD_VFS_PACKAGE_LICENSE "LGPL-2.1-or-later")
    set(CPACK_RPM_SACD_VFS_PACKAGE_SUMMARY "Mount SACD ISOs as directories with DSF files")
    set(CPACK_RPM_SACD_VFS_PACKAGE_DESCRIPTION
        "SACD Virtual Filesystem - mount SACD ISOs as directories with DSF files.\nPresents SACD ISO disc images as browseable directory trees containing\nstandard DSF audio files. Useful for music servers like Roon.")

    # Mark config as %config(noreplace) so RPM preserves user edits
    set(CPACK_RPM_SACD_VFS_USER_FILELIST
        "%config(noreplace) /etc/sacd-vfs/sacd-vfs.conf")

    set(CPACK_RPM_SACD_VFS_POST_INSTALL_SCRIPT_FILE
        "${CMAKE_SOURCE_DIR}/packaging/linux/rpm/post_install.sh")
    set(CPACK_RPM_SACD_VFS_PRE_UNINSTALL_SCRIPT_FILE
        "${CMAKE_SOURCE_DIR}/packaging/linux/rpm/pre_uninstall.sh")
    set(CPACK_RPM_SACD_VFS_POST_UNINSTALL_SCRIPT_FILE
        "${CMAKE_SOURCE_DIR}/packaging/linux/rpm/post_uninstall.sh")
endif()

# -- Include CPack (writes CPackConfig.cmake from variables set above) --------

unset(CPack_CMake_INCLUDED)
include(CPack)
if(APPLE)
    include(CPackIFW OPTIONAL RESULT_VARIABLE _cpack_ifw_included)
endif()

# -- Component definitions (must come AFTER include(CPack)) -------------------

# Application component: GUI app + shared library + Qt runtime
if(TARGET nexus-forge)
    set(_app_display "Nexus Forge and Nexus Player")
    set(_app_desc "Desktop applications with Qt runtime and shared libraries")
else()
    set(_app_display "DSD Shared Library")
    set(_app_desc "DSD shared library (dsd.dll)")
endif()

# Inno Setup selects the components of the first type
cpack_add_install_type(standard DISPLAY_NAME "Application and command-line tools")
cpack_add_install_type(full DISPLAY_NAME "Everything, with development files")

cpack_add_component(dsd_application
    DISPLAY_NAME "${_app_display}"
    DESCRIPTION "${_app_desc}"
    REQUIRED
)

# CLI tools component
cpack_add_component(dsd_clitools
    DISPLAY_NAME "Command-Line Tools"
    DESCRIPTION "dsdctl, ps3drive-tool, and sacd-vfs command-line utilities"
    DEPENDS dsd_application
    INSTALL_TYPES standard full
)

# Development files component
cpack_add_component(dsd_development
    DISPLAY_NAME "Development Files"
    DESCRIPTION "C headers and import library (libdsd.lib) for development"
    DISABLED
    DEPENDS dsd_application
    INSTALL_TYPES full
)

# -- IFW component customisation (only when CPackIFW was loaded) --------------

if(_cpack_ifw_included)
    cpack_ifw_configure_component(dsd_application
        DISPLAY_NAME "${_app_display}"
        DESCRIPTION "${_app_desc}"
        SORTING_PRIORITY 100
        FORCED_INSTALLATION
        SCRIPT "${CMAKE_SOURCE_DIR}/cmake/ifw/installscript.qs"
    )

    cpack_ifw_configure_component(dsd_clitools
        DISPLAY_NAME "Command-Line Tools"
        DESCRIPTION "dsdctl, ps3drive-tool, and sacd-vfs command-line utilities"
        SORTING_PRIORITY 90
        DEPENDS dsd_application
    )

    cpack_ifw_configure_component(dsd_development
        DISPLAY_NAME "Development Files"
        DESCRIPTION "C headers and import library (libdsd.lib) for development"
        SORTING_PRIORITY 80
        DEFAULT FALSE
        DEPENDS dsd_application
    )
endif()

# -- Linux install rules & component (must come AFTER include(CPack)) ---------

if(UNIX AND NOT APPLE)
    install(FILES "${CMAKE_SOURCE_DIR}/packaging/linux/sacd-vfs.service"
        DESTINATION lib/systemd/system
        COMPONENT sacd_vfs)

    # Use absolute /etc path so it doesn't end up under CMAKE_INSTALL_PREFIX
    install(FILES "${CMAKE_SOURCE_DIR}/packaging/linux/sacd-vfs.conf"
        DESTINATION /etc/sacd-vfs
        COMPONENT sacd_vfs)

    install(PROGRAMS "${CMAKE_SOURCE_DIR}/packaging/linux/sacd-vfs-helper.sh"
        DESTINATION lib/sacd-vfs
        COMPONENT sacd_vfs)

    # Copyright and changelog for Debian policy compliance
    install(FILES "${CMAKE_SOURCE_DIR}/packaging/linux/copyright"
        DESTINATION share/doc/sacd-vfs
        COMPONENT sacd_vfs)

    # Compress changelog at install time (Debian policy requires .gz)
    find_program(GZIP_EXE gzip)
    if(GZIP_EXE)
        set(_cl_src "${CMAKE_SOURCE_DIR}/packaging/linux/changelog")
        set(_cl_gz "${CMAKE_BINARY_DIR}/changelog.gz")
        execute_process(
            COMMAND ${GZIP_EXE} -9 -n -c "${_cl_src}"
            OUTPUT_FILE "${_cl_gz}")
        install(FILES "${_cl_gz}"
            DESTINATION share/doc/sacd-vfs
            COMPONENT sacd_vfs)
    endif()

    cpack_add_component(sacd_vfs
        DISPLAY_NAME "SACD VFS Service"
        DESCRIPTION "SACD FUSE virtual filesystem with systemd service"
    )
endif()

# Building

How to build DSD Nexus from source and make its packages. To install a ready-made package, see
[installation.md](installation.md). How the parts work is in [architecture.md](architecture.md).

## Requirements

- CMake 3.20+
- MSVC or GCC 11+
- Qt6 (Core, Gui, Widgets) for Nexus Forge (optional -- skipped if not found)
- Qt6 6.4 or later with Multimedia and Quick, of the same version, for Nexus Player (optional -- skipped if not found).
  On Linux it also needs Qt DBus and the ALSA library. Windows needs no ASIO SDK.
- WinFSP (Windows), libfuse3 (Linux), or macFUSE (macOS) for sacd-vfs

### Optional System Dependencies (Linux)

The build system will automatically fetch and compile external libraries (FLAC, mbedTLS) if they are not found on your system. However, using system packages is **recommended** to avoid compilation overhead and reduce build times.

**Ubuntu/Debian:**
```bash
sudo apt install pkg-config libflac-dev libmbedtls-dev libfuse3-dev
```

**Fedora/RHEL:**
```bash
sudo dnf install pkgconfig flac-devel mbedtls-devel fuse3-devel
```

**Arch Linux:**
```bash
sudo pacman -S pkgconf flac mbedtls fuse3
```

When these packages are installed, CMake will automatically detect and use them instead of fetching from GitHub. Note: `libfuse3-dev` is required for building the `sacd-vfs` FUSE filesystem tool.

### Qt6 for Nexus Forge and Nexus Player (Optional)

Qt6 is required to build the desktop applications. If Qt6 is not found, CMake will skip them and only build the command-line tools and libraries. **Nexus Player** also needs the Multimedia and Quick modules. With the Qt installer, add *Qt Multimedia* and *Qt Shader Tools*.

**Installation:**

**Ubuntu/Debian:**
```bash
sudo apt install qt6-base-dev qt6-tools-dev qt6-tools-dev-tools
sudo apt install qt6-declarative-dev qt6-multimedia-dev \
    qml6-module-qtquick-{controls,dialogs,layouts,shapes,templates,window} \
    qml6-module-{qtqml-workerscript,qt-labs-folderlistmodel} \
    libasound2-dev    # Nexus Player
```

**Fedora/RHEL:**
```bash
sudo dnf install qt6-qtbase-devel qt6-qttools-devel
sudo dnf install qt6-qtdeclarative-devel qt6-qtmultimedia-devel alsa-lib-devel    # Nexus Player
```

**Arch Linux:**
```bash
sudo pacman -S qt6-base qt6-tools
sudo pacman -S qt6-declarative qt6-multimedia alsa-lib    # Nexus Player
```

After installing Qt6, reconfigure CMake to detect it:
```bash
cmake -B build
```

CMake will automatically detect Qt6 and enable building the applications. If Qt6 is not automatically detected, you may need to specify the Qt6 installation path:
```bash
cmake -B build -DCMAKE_PREFIX_PATH=/usr/lib/x86_64-linux-gnu/cmake
```

## Building

```bash
cmake -B build -G "Visual Studio 17 2022" -A x64 \
    -DCMAKE_PREFIX_PATH=C:/Qt/6.8.0/msvc2022_64

cmake --build build --config Release
```

### Build Options

| Option | Default | Description |
|--------|---------|-------------|
| `BUILD_SHARED_LIBS` | `ON` | Build shared libraries (required for LGPL compliance) |
| `BUILD_EXTRAS` | `ON` | Build applications (nexus-forge, nexus-player, dsdctl, etc.) |
| `BUILD_EXAMPLES` | `ON` | Build example programs |
| `BUILD_TESTS` | `ON` | Build test suite |
| `ENABLE_COVERAGE` | `OFF` | Enable code coverage (GCC only) |
| `ENABLE_ASAN` | `OFF` | Enable Address Sanitizer |
| `ENABLE_UBSAN` | `OFF` | Enable Undefined Behavior Sanitizer (GCC and Clang) |
| `ENABLE_TSAN` | `OFF` | Enable Thread Sanitizer (GCC and Clang, not together with `ENABLE_ASAN`) |

Use the sanitizers with `-DCMAKE_BUILD_TYPE=RelWithDebInfo`. A release build turns on link-time
optimization, and the two together can use up the memory of the computer.

### Installing Without a Package

```bash
cmake --install build --config Release --prefix /path/to/install
```

## Creating an Installer (Windows)

The project uses [Inno Setup](https://jrsoftware.org/isinfo.php) via CMake's CPack generator to produce a Windows installer with component selection.

### Prerequisites

1. **Qt6** -- shared libraries (already required for building nexus-forge)
2. **Inno Setup** 6.3 or later -- download from [jrsoftware.org](https://jrsoftware.org/isdl.php)
3. **CMake** 3.27 or later

### Building the Installer

```bash
# Configure with the Qt path
cmake -B build -G "Visual Studio 17 2022" -A x64 \
    -DCMAKE_PREFIX_PATH=C:/Qt/6.10.2/msvc2022_64

# Build
cmake --build build --config Release

# Create installer
cd build
cpack -C Release
```

The installer is output as `build/dsd-nexus-<version>-win64-setup.exe`.

On Windows on Arm, use `-A ARM64` and the Arm64 version of Qt. The installer name then has `win-arm64`.
Building for Arm64 on an x64 computer is not supported.

### Installer Components

The installer presents three selectable components:

| Component | Contents | Default |
|-----------|----------|---------|
| **Nexus Forge and Nexus Player** | nexus-forge.exe, nexus-player.exe, dsd.dll, Qt6 and Visual C++ runtime DLLs, Qt6 plugins | Always installed |
| **Command-Line Tools** | dsdctl.exe, ps3drive-tool.exe, sacd-vfs.exe | Selected |
| **Development Files** | C headers, dsd.lib import library, pkg-config and CMake config files | Not selected |

### How It Works

- **windeployqt** runs automatically as a post-build step of nexus-forge and nexus-player. It scans the executables for Qt module dependencies and stages all required Qt DLLs and plugins into `build/qt_deploy/`.
- **CPack** collects all install targets (executables, libraries, headers) organized by component and feeds them to the Inno Setup compiler to produce the final installer.
- The packaging configuration lives in [cmake/packaging.cmake](../cmake/packaging.cmake), and the code that Setup runs in [packaging/windows/setup.pas](../packaging/windows/setup.pas).

### Fallback

If Inno Setup is not installed, you can still create a tarball/zip:

```bash
cd build
cpack -G TGZ -C Release
```

## Building on macOS

### Prerequisites

- **Xcode Command Line Tools** (`xcode-select --install`)
- **CMake** -- install from [cmake.org](https://cmake.org/download/) or via Homebrew (`brew install cmake`)
- **macFUSE** -- required for sacd-vfs ([osxfuse.github.io](https://osxfuse.github.io/))
- **Qt6** -- required for nexus-forge GUI. Install via [Qt Online Installer](https://www.qt.io/download-qt-installer)
- **Qt Installer Framework** -- required for creating the installer. Install via Qt Maintenance Tool

PS3 drive support is automatically disabled on macOS (no SCSI pass-through).

### Building

**ARM64 only** (Apple Silicon):
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_EXTRAS=ON \
    -DCMAKE_PREFIX_PATH=$HOME/Qt/6.10.2/macos

cmake --build build --config Release -j$(sysctl -n hw.ncpu)
```

**Universal binary** (ARM64 + Intel x86_64):
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_EXTRAS=ON \
    -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" \
    -DCMAKE_PREFIX_PATH=$HOME/Qt/6.10.2/macos

cmake --build build --config Release -j$(sysctl -n hw.ncpu)
```

### Creating the macOS Installer

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_EXTRAS=ON \
    -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" \
    -DCMAKE_PREFIX_PATH=$HOME/Qt/6.10.2/macos \
    -DCPACK_IFW_ROOT=$HOME/Qt/Tools/QtInstallerFramework/4.10

cmake --build build --config Release -j$(sysctl -n hw.ncpu)

cd build
cpack -G IFW -C Release
```

The installer is output as `build/dsd-nexus-<version>-macos-universal-setup.dmg`.

Nexus Forge and Nexus Player are built as self-contained `.app` bundles with all Qt frameworks embedded via `macdeployqt`. The CLI tools (dsdctl, sacd-vfs) and libdsd.dylib are installed alongside.

## Linux Packages

Install the [dependencies](#optional-system-dependencies-linux), and also
`qt6-base-dev libqt6svg6-dev qt6-declarative-dev qt6-multimedia-dev libasound2-dev dpkg-dev file` for `.deb` packages or
`qt6-qtbase-devel qt6-qtsvg-devel qt6-qtdeclarative-devel qt6-qtmultimedia-devel alsa-lib-devel rpm-build` for `.rpm` packages.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build -j$(nproc)
cd build && cpack -G DEB -C Release   # or -G RPM
```

- `nexus-forge` and `nexus-player` are left out when their parts of Qt6 are not found, and `sacd-vfs` when libfuse3 is not found.
- `-DSACD_VFS_ONLY=ON` with `--target sacd-vfs` builds and packages only `sacd-vfs`.
- Packages depend on the shared libraries they were built with, and may not install on another release of
  the distribution. `-DFUSE_STATIC=ON` builds libfuse3 in. Libraries that CMake fetches because their
  development package is not installed are always built in.

The devcontainer builds the `sacd-vfs` package on Windows or any host with Docker:

```bash
docker build -t sacd-vfs-pkg .devcontainer/
docker run --rm -v "$(pwd):/workspace" sacd-vfs-pkg bash -c '
    cmake -B build-pkg -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
          -DBUILD_TESTS=OFF -DBUILD_EXAMPLES=OFF -DSACD_VFS_ONLY=ON
    cmake --build build-pkg --target sacd-vfs -j$(nproc)
    cd build-pkg && cpack -G DEB -C Release
'
```

### Building the AppImage

```bash
packaging/linux/appimage.sh build
```

- Makes `build/nexus-forge-<version>-<architecture>.AppImage` from a build with `-DCMAKE_INSTALL_PREFIX=/usr`.
- Needs `curl`, `file` and `qmake6`. It downloads its tools; `packaging/linux/appimage.sha256` has their
  checksums.
- The result does not start on systems with an older glibc than the one it was built on.

### Building the Arch Package

```bash
cd packaging/arch
makepkg -s
```

Or from a non-Arch host with Docker:

```bash
docker run --rm -v "$(pwd):/workspace:ro" archlinux:latest bash -c '
    pacman -Syu --noconfirm base-devel cmake fuse3 mbedtls
    useradd -m builder && echo "builder ALL=(ALL) NOPASSWD: ALL" >> /etc/sudoers
    cp -r /workspace /home/builder/src && chown -R builder:builder /home/builder/src
    su - builder -c "cd /home/builder/src/packaging/arch && makepkg -s --noconfirm"
'
```

## Project Structure (Pitchfork Layout)

```
libs/               Library subprojects
  libsautil/        Shared utility functions (memory, string, logging, threading)
  libdsdiff/        DSDIFF container format
  libdsf/           DSF container format
  libdst/           DST decoder
  libdsdpcm/        DSD to PCM conversion (C wrapper for C++ core)
  libsacd/          SACD ISO / network reader
  libsacdvfs/       SACD virtual filesystem
  libdsdpipe/       DSD audio pipeline
  libdsdid3/        ID3v2 tag writer shared by libsacdvfs and libdsdpipe (internal)
  libsacdsidecar/   Reader for edited tags, shared by libsacdvfs and libdsdpipe (internal)
  libsg3/           SCSI generic interface
  libps3drive/      PS3 drive communication
extras/             Applications
  nexus-forge/      Qt6 desktop GUI for DSD audio conversion and SACD extraction
  nexus-player/     Qt6 player for SACD images, DSF and DSDIFF files
  dsdctl/           Unified DSD command-line tool (convert, extract, info)
  ps3-drive/        PS3 BluRay drive utility
  sacd-vfs/         FUSE filesystem mount for SACD images
external/           Third-party vendored code
```

All library subprojects are compiled as OBJECT libraries, except the static libdsdid3, and combined into a single umbrella shared library (`libdsd` / `dsd.dll`).

## Libraries

- **libsautil** — Shared utility functions used across all libraries (memory allocation, string handling, logging, threading).
- **libdsdiff** — Reader/writer for the DSDIFF container format.
- **libdsf** — Reader/writer for the DSF container format.
- **libdst** — DST (Direct Stream Transfer) lossless decoder for compressed DSD streams.
- **libdsdpcm** — DSD-to-PCM conversion engine with configurable sample rate and bit depth.
- **libsacd** — SACD disc image and network stream parser (TOC, track layout, metadata).
- **libsacdvfs** — Virtual filesystem layer that presents SACD ISOs as directories of DSF files with on-the-fly conversion.
- **libdsdpipe** — High-level DSD audio pipeline coordinating format detection, decoding, and output.
- **libdsdid3** — Internal writer for the ID3v2 tags of libsacdvfs and libdsdpipe. Not installed.
- **libsacdsidecar** — Internal reader for the sidecar files with edited tags of SACD images. Not installed.
- **libsg3** — Cross-platform SCSI generic command interface (Linux, FreeBSD, Windows).
- **libps3drive** — PS3 Blu-ray drive communication with BD authentication and SAC key exchange for SACD decryption.

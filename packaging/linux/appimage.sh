#!/bin/sh
# Makes an AppImage of Nexus Forge from a build with -DCMAKE_INSTALL_PREFIX=/usr.
# Usage: appimage.sh <build directory>
# It runs on systems with the same or a newer glibc than this one.
set -eu

here=$(realpath "$(dirname "$0")")
build=$(realpath "$1")
version=$(sed -n "s/^CMAKE_PROJECT_VERSION:STATIC=//p" "$build/CMakeCache.txt")
arch=$(uname -m)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

fetch() { # <repository> <tag> <file>
    curl -fsSL -o "$work/$3" "https://github.com/$1/releases/download/$2/$3"
    chmod +x "$work/$3"
}
fetch linuxdeploy/linuxdeploy 1-alpha-20251107-1 "linuxdeploy-$arch.AppImage"
fetch linuxdeploy/linuxdeploy-plugin-qt 1-alpha-20250213-1 "linuxdeploy-plugin-qt-$arch.AppImage"
fetch AppImage/type2-runtime 20251108 "runtime-$arch"
(cd "$work" && sha256sum --check --strict --ignore-missing "$here/appimage.sha256")

for component in dsd_library dsd_application; do
    DESTDIR="$work/AppDir" cmake --install "$build" --component "$component"
done

# linuxdeploy takes all plugins of a module that it finds through qmake. Nexus Forge needs none of Qt Multimedia,
# and they bring FFmpeg and GStreamer.
mkdir "$work/plugins"
find "$(/usr/bin/qmake6 -query QT_INSTALL_PLUGINS)" -mindepth 1 -maxdepth 1 ! -name multimedia \
    -exec ln -s -t "$work/plugins" {} +
cat > "$work/qmake" << END
#!/bin/sh
/usr/bin/qmake6 "\$@" | sed 's|^QT_INSTALL_PLUGINS:.*|QT_INSTALL_PLUGINS:$work/plugins|'
END
chmod +x "$work/qmake"

export APPIMAGE_EXTRACT_AND_RUN=1
export QMAKE="$work/qmake"
export LDAI_RUNTIME_FILE="$work/runtime-$arch"
export LD_LIBRARY_PATH="$build/lib/Release"
export LDAI_OUTPUT="$build/nexus-forge-$version-$arch.AppImage"
"$work/linuxdeploy-$arch.AppImage" --appdir "$work/AppDir" --plugin qt --output appimage

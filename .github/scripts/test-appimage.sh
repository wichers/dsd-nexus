#!/bin/sh
# Starts the AppImage in a clean container, on a virtual screen.
# Usage: test-appimage.sh <image> <file.AppImage>
set -eu

if [ "$1" != --inside ]; then
    exec docker run --rm -v "$(realpath "$2"):/nexus-forge:ro" -v "$(realpath "$0"):/test.sh:ro" \
        "$1" sh /test.sh --inside
fi

# Libraries that every desktop has. An AppImage does not bring them, because they belong to the drivers
# and settings of the system.
if command -v apt-get > /dev/null; then
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -qq
    apt-get install -y -qq --no-install-recommends xvfb xauth libegl1 libgl1 libopengl0 libfontconfig1 \
        libx11-xcb1 libharfbuzz0b libgpg-error0 libasound2 fonts-dejavu-core > /dev/null
elif command -v dnf > /dev/null; then
    dnf install -y -q xorg-x11-server-Xvfb xauth mesa-libEGL mesa-libGL libglvnd-opengl fontconfig \
        libX11-xcb harfbuzz alsa-lib dejavu-sans-fonts > /dev/null
elif command -v pacman > /dev/null; then
    pacman -Syu --noconfirm --quiet xorg-server-xvfb xorg-xauth libglvnd mesa fontconfig libx11 harfbuzz \
        alsa-lib ttf-dejavu > /dev/null
else
    zypper --quiet --non-interactive install --no-recommends xorg-x11-server-Xvfb xauth Mesa-libEGL1 \
        Mesa-libGL1 libglvnd fontconfig libX11-xcb1 libharfbuzz0 libSM6 libasound2 libcom_err2 dejavu-fonts \
        tar gzip > /dev/null
fi

# Nexus Forge has no use for them, and they are large
/nexus-forge --appimage-extract > /dev/null
if ls -R squashfs-root | grep -E '^lib(av|gst)'; then exit 1; fi

# There is no FUSE in the container
export APPIMAGE_EXTRACT_AND_RUN=1
Xvfb :99 -screen 0 1280x800x24 > /dev/null 2>&1 &
sleep 2

# Still running when the time is up means that it started
status=0
DISPLAY=:99 QT_QPA_PLATFORM=xcb timeout 10 /nexus-forge || status=$?
test "$status" = 124
echo "== The AppImage works"

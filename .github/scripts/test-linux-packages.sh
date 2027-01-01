#!/bin/sh
# Installs all packages in a clean container and runs the programs in them.
# Usage: test-linux-packages.sh <image> <directory with .deb or .rpm files>
set -eu

if [ "$1" != --inside ]; then
    # Mounting needs the device and the capability; the default AppArmor profile forbids it
    exec docker run --rm --device /dev/fuse --cap-add SYS_ADMIN --security-opt apparmor=unconfined \
        -v "$(realpath "$2"):/packages:ro" -v "$(realpath "$0"):/test.sh:ro" \
        "$1" sh /test.sh --inside
fi

if command -v apt-get > /dev/null; then
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -qq
    apt-get install -y --no-install-recommends /packages/*.deb
    apt-get install -y -qq --no-install-recommends gcc libc6-dev > /dev/null
else
    # Fedora has Qt 6 itself
    grep -q '^ID=.*fedora' /etc/os-release || dnf install -y -q epel-release
    dnf install -y /packages/*.rpm
    dnf install -y -q gcc
fi

echo "== Command-line tools"
dsdctl --help > /dev/null
test -x /usr/bin/ps3drive-tool

for program in nexus-forge nexus-player; do
    echo "== $program"
    # Still running when the time is up means that it started
    status=0
    QT_QPA_PLATFORM=offscreen timeout 5 $program || status=$?
    test "$status" = 124
done

echo "== Development files"
echo '#include <libsacd/sacd.h>
int main(void) { sacd_destroy(sacd_create()); return 0; }' > /tmp/hello.c
cc /tmp/hello.c -ldsd -o /tmp/hello
/tmp/hello

echo "== Mount"
mkdir /tmp/source /tmp/mount
echo hello > /tmp/source/file.txt
sacd-vfs -f /tmp/source /tmp/mount &
tries=0
until [ -e /tmp/mount/file.txt ]; do
    tries=$((tries + 1))
    test "$tries" -le 50
    sleep 0.1
done
test "$(cat /tmp/mount/file.txt)" = hello
fusermount3 -u /tmp/mount
wait $!

echo "== All packages work"

#!/bin/sh
# Courage Reborn for Linux ARM64: check the bundle on a distribution it was not built on (CI runs
# this in a Fedora container, the base ArmadaOS uses). Every bundled program and library must find
# all of its libraries among the bundle and what any Fedora desktop has, and the game must start
# far enough to print its options.
#   test-in-container.sh /path/CourageReborn-<arch>.tar.gz
set -eu
dnf -y -q install mesa-libGL mesa-libEGL libglvnd-glx libglvnd-opengl mesa-vulkan-drivers vulkan-loader \
    libX11 libXext libXrandr libXi libXcursor libXinerama libXrender libXtst libXfixes libXScrnSaver \
    libxkbcommon libwayland-client libwayland-cursor libwayland-egl libdecor libdrm mesa-libgbm \
    alsa-lib pulseaudio-libs pipewire-libs dbus-libs systemd-libs fontconfig freetype libuuid \
    file findutils >/dev/null
W=$(mktemp -d)
tar -C "$W" -xzf "$1"
B=$(ls -d "$W"/CourageReborn-*)
echo "== libraries"
missing=$(mktemp)
find "$B/usr" -type f | while read -r f; do
    file -b "$f" | grep -q '^ELF' || continue
    ldd "$f" 2>/dev/null | awk -v f="${f#$B/}" '/not found/ {print f ": " $1}'
done | sort -u > "$missing"
if [ -s "$missing" ]; then echo "missing libraries:"; cat "$missing"; exit 1; fi
echo "all found"
echo "== the game"
"$B/CourageReborn" --help
echo "test-in-container: OK"

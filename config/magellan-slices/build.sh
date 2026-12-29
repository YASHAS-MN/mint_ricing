#!/usr/bin/env bash
# Rebuilds the picker from src/. Needs only gcc and the libraries already installed.
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
P=/usr/share/wayland-protocols
gen() { wayland-scanner client-header "$1" "$t/$2.h"; wayland-scanner private-code "$1" "$t/$2.c"; }
gen src/wlr-layer-shell-unstable-v1.xml layer-shell
gen $P/stable/xdg-shell/xdg-shell.xml xdg-shell
gen $P/staging/cursor-shape/cursor-shape-v1.xml cursor-shape
gen "$(ls $P/stable/tablet/tablet-v2.xml $P/unstable/tablet/tablet-unstable-v2.xml 2>/dev/null | head -1)" tablet
gcc -std=gnu17 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-incompatible-pointer-types -I"$t" src/slices.c "$t"/*.c -o "$t/out" \
  $(pkg-config --cflags --libs egl glesv2 wayland-client wayland-egl xkbcommon libjpeg) -lm -pthread
mv "$t/out" magellan-slices
echo "built $(stat -c %s magellan-slices) bytes"

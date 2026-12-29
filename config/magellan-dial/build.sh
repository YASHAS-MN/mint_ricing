#!/usr/bin/env bash
# Rebuilds the dial from src/. Needs only gcc and the libraries already installed.
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
gen() { wayland-scanner client-header "$1" "$t/$2.h"; wayland-scanner private-code "$1" "$t/$2.c"; }
gen src/wlr-layer-shell-unstable-v1.xml layer-shell
gen src/ext-idle-notify-v1.xml idle
gen /usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml xdg-shell
gcc -std=gnu17 -O3 -ffast-math -Wall -Wextra -Wno-misleading-indentation -Wno-incompatible-pointer-types -I"$t" src/dial.c "$t"/*.c -o "$t/out" \
  $(pkg-config --cflags --libs wayland-client freetype2 fontconfig) -l:libharfbuzz.so.0 -l:libsystemd.so.0 -lm
mv "$t/out" "${1:-magellan-dial}"
echo "built $(stat -c %s magellan-dial) bytes"

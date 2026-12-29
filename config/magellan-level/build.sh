#!/usr/bin/env bash
# Rebuilds the volume and brightness compass from src/. Needs only gcc and the libraries already installed.
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
gen() { wayland-scanner client-header "$1" "$t/$2.h"; wayland-scanner private-code "$1" "$t/$2.c"; }
gen src/wlr-layer-shell-unstable-v1.xml layer-shell
gen /usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml xdg-shell
gcc -std=gnu17 -O2 -Wall -Wextra -Wno-misleading-indentation -Wno-incompatible-pointer-types -I"$t" src/level.c "$t"/*.c -o "$t/out" \
  $(pkg-config --cflags --libs wayland-client freetype2 fontconfig libpulse) -lm
mv "$t/out" magellan-level
echo "built $(stat -c %s magellan-level) bytes"

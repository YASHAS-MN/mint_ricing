#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"
for x in gcc pkg-config wayland-scanner; do
    command -v "$x" >/dev/null || { echo "Missing build tool: $x" >&2; exit 1; }
done
if ! pkg-config --exists cairo wayland-client; then
    echo "Development headers missing. Install locally with:" >&2
    echo "sudo apt install build-essential pkg-config libcairo2-dev libwayland-dev wayland-protocols" >&2
    exit 1
fi
protocol="${MAGELLAN_LAYER_XML:-../magellan-dial/src/wlr-layer-shell-unstable-v1.xml}"
if [[ -z "${MAGELLAN_LAYER_XML:-}" && ! -r "$protocol" ]]; then protocol="$HOME/.config/magellan-dial/src/wlr-layer-shell-unstable-v1.xml"; fi
xdg="$(pkg-config --variable=pkgdatadir wayland-protocols 2>/dev/null || true)/stable/xdg-shell/xdg-shell.xml"
if [[ ! -r "$xdg" ]]; then xdg=/usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml; fi
[[ -r "$protocol" && -r "$xdg" ]] || { echo "Missing layer-shell or xdg-shell XML. Existing Magellan dial supplies the layer-shell XML." >&2; exit 1; }
temp="$(mktemp -d)"
trap 'rm -rf "$temp"' EXIT
wayland-scanner client-header "$protocol" "$temp/layer-shell.h"
wayland-scanner private-code "$protocol" "$temp/layer-shell.c"
wayland-scanner client-header "$xdg" "$temp/xdg-shell.h"
wayland-scanner private-code "$xdg" "$temp/xdg-shell.c"
gcc -std=gnu17 -O2 -Wall -Wextra -I"$temp" monitor.c render.c metrics.c "$temp/layer-shell.c" "$temp/xdg-shell.c" \
    $(pkg-config --cflags --libs cairo wayland-client) -lm -o "$temp/magellan-monitor"
# Verify rendering with the original local Tux asset before installing the binary.
"$temp/magellan-monitor" --render "$temp/preview.png"
install -m 0755 "$temp/magellan-monitor" ./magellan-monitor
install -m 0644 "$temp/preview.png" ./preview.png
echo "Built ./magellan-monitor and ./preview.png. Running desktop unchanged."

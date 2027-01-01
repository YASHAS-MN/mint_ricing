#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"
for tool in gcc pkg-config wayland-scanner; do
    command -v "$tool" >/dev/null || { echo "Missing build tool: $tool" >&2; exit 1; }
done
deps=(wayland-client wayland-cursor cairo pangocairo xkbcommon json-c glib-2.0)
if ! pkg-config --exists "${deps[@]}"; then
    echo "Missing development libraries:" >&2
    pkg-config --print-errors --exists "${deps[@]}" || true
    echo "sudo apt install build-essential pkg-config libwayland-dev wayland-protocols libcairo2-dev libpango1.0-dev libxkbcommon-dev libjson-c-dev" >&2
    exit 1
fi
protocol="${MAGELLAN_LAYER_XML:-}"
if [[ -z "$protocol" ]]; then
    for component in dial slices windows level; do
        candidate="../magellan-$component/src/wlr-layer-shell-unstable-v1.xml"
        if [[ ! -r "$candidate" ]]; then candidate="$HOME/.config/magellan-$component/src/wlr-layer-shell-unstable-v1.xml"; fi
        if [[ -r "$candidate" ]]; then protocol="$candidate"; break; fi
    done
fi
xdg="$(pkg-config --variable=pkgdatadir wayland-protocols 2>/dev/null || true)/stable/xdg-shell/xdg-shell.xml"
[[ -r "$xdg" ]] || xdg=/usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml
[[ -r "$protocol" && -r "$xdg" ]] || { echo "Missing layer-shell or xdg-shell XML. Set MAGELLAN_LAYER_XML to the existing protocol path." >&2; exit 1; }
temp="$(mktemp -d)"
trap 'rm -rf "$temp"' EXIT
wayland-scanner client-header "$protocol" "$temp/layer-shell.h"
wayland-scanner private-code "$protocol" "$temp/layer-shell.c"
wayland-scanner client-header "$xdg" "$temp/xdg-shell.h"
wayland-scanner private-code "$xdg" "$temp/xdg-shell.c"
gcc -std=gnu17 -O2 -Wall -Wextra -Wformat=2 -I"$temp" main.c model.c ui.c "$temp/layer-shell.c" "$temp/xdg-shell.c" \
    $(pkg-config --cflags --libs "${deps[@]}") -lm -o "$temp/magellan-atlas"
"$temp/magellan-atlas" --bindings sample.json --dump > "$temp/test.txt"
grep -F 'Super + 1–0' "$temp/test.txt" >/dev/null
"$temp/magellan-atlas" --bindings sample.json --query 'Super + 5' --dump | grep -F 'Switch numbered workspace' >/dev/null
"$temp/magellan-atlas" --bindings sample.json --render "$temp/preview.png"
install -m 0755 "$temp/magellan-atlas" ./magellan-atlas
install -m 0644 "$temp/preview.png" ./preview.png
echo "Built ./magellan-atlas and ./preview.png. No configuration changed."

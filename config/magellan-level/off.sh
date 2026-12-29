#!/usr/bin/env bash
# Gives volume and brightness back to Noctalia's popup, as it was before.
set -euo pipefail
d=$(dirname "$(readlink -f "$0")"); c="$HOME/.config/hypr/hyprland.conf"
sed -i --follow-symlinks -e '/^# Magellan level$/d' -e '/magellan-level\/level.conf/d' "$c"
pkill -x magellan-level || true
if [ -e "$d/before.txt" ]; then while read -r k v; do noctalia msg config-set "osd.kinds.$k" "$v" >/dev/null; done < "$d/before.txt"; rm "$d/before.txt"; fi
hyprctl reload >/dev/null
echo "Noctalia's own popup is back."

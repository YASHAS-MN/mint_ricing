#!/usr/bin/env bash
# Shows volume and brightness as a small compass, and switches off only those two in Noctalia's popup.
set -euo pipefail
d=$(dirname "$(readlink -f "$0")"); c="$HOME/.config/hypr/hyprland.conf"; line='source = ~/.config/magellan-level/level.conf'
if [ ! -e "$d/before.txt" ]; then
  for k in volume_output brightness; do echo "$k $(noctalia msg config-get osd.kinds.$k)"; done > "$d/before.txt.new"
  if grep -qvE '^[a-z_]+ (true|false)$' "$d/before.txt.new"; then rm "$d/before.txt.new"; echo "Noctalia did not answer as expected, so nothing was changed." >&2; exit 1; fi
  mv "$d/before.txt.new" "$d/before.txt"
fi
for k in volume_output brightness; do noctalia msg config-set osd.kinds.$k false >/dev/null; done
if ! grep -qxF "$line" "$c"; then cp -pL "$c" "$c.backup-level-$(date +%Y%m%d-%H%M%S)"; printf '# Magellan level\n%s\n' "$line" >> "$c"; hyprctl reload >/dev/null; fi
pgrep -x magellan-level >/dev/null || hyprctl dispatch exec '~/.config/magellan-level/magellan-level' >/dev/null
echo "The volume and brightness compass is on. To go back: ~/.config/magellan-level/off.sh"

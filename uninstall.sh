#!/usr/bin/env bash
# Takes out what install.sh put in and restores what it replaced. Removed files are kept in a dated folder, not deleted.
set -euo pipefail
dry=0; case "${1:-}" in "") ;; --dry-run) dry=1 ;; *) echo "use: uninstall.sh [--dry-run]" >&2; exit 2 ;; esac
conf="$HOME/.config"; state="$HOME/.local/state/magellan"; list="$state/installed.txt"; hypr="$conf/hypr/hyprland.conf"
[ -f "$list" ] || { echo "Nothing to remove: install.sh has not been run for this user."; exit 0; }
if [ -e /usr/share/backgrounds/magellan/login.png ]; then echo "The login screen still uses the compass. First run: sudo $conf/magellan-login/login-off.sh" >&2; (( dry )) || exit 1; fi
away="$state/removed-$(date +%Y%m%d-%H%M%S)"
if [ -e "$conf/magellan-lock/before.toml" ]; then echo "Lock screen: back to the old one"; (( dry )) || bash "$conf/magellan-lock/off.sh"; fi
if [ -f "$hypr" ] && grep -q '^source = ~/.config/hypr/magellan.conf$' "$hypr"; then
  echo "Hyprland: remove the source line"; (( dry )) || sed -i --follow-symlinks '\|^source = ~/.config/hypr/magellan.conf$|d' "$hypr"
fi
if [ -e "$conf/magellan-level/before.txt" ]; then echo "Volume popup: back to the old one"; (( dry )) || bash "$conf/magellan-level/off.sh"; fi
if [ -e "$conf/magellan-panels/before.json" ]; then echo "Bar and popups: back to the old ones"; (( dry )) || bash "$conf/magellan-panels/off.sh"; fi
while IFS= read -r f; do
  [ -e "$f" ] || continue
  old=""; for b in "$state"/backup-*; do if [ -e "$b$f" ]; then old="$b$f"; break; fi; done       # the oldest copy is the original
  if [ -n "$old" ]; then echo "  restore  $f"; else echo "  remove   $f"; fi
  (( dry )) && continue
  mkdir -p "$away$(dirname "$f")"; cp -pL "$f" "$away$f"
  if [ -n "$old" ]; then cat "$old" > "$f"; else rm "$f"; fi
done < "$list"
if (( dry )); then echo "Dry run: nothing was changed."; exit 0; fi
pkill -x magellan-dial || true
mv "$list" "$away/installed.txt"
find "$conf"/magellan-{dial,slices,windows,drop,lock,level,panels,logo,login} -type d -empty -delete 2>/dev/null || true
hyprctl reload >/dev/null 2>&1 || true
echo "Done. Removed files are in $away. If you added the greeting to ~/.bashrc, take those lines out too."

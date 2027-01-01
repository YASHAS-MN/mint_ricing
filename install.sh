#!/usr/bin/env bash
# Installs the Magellan desktop for the current user. Never uses sudo.
#   ./install.sh --dry-run   shows every step and changes nothing
#   ./install.sh             builds, backs up what it replaces, installs
set -euo pipefail
[ "$(id -u)" -ne 0 ] || { echo "Please run this as your normal user, not with sudo." >&2; exit 1; }
dry=0; case "${1:-}" in "") ;; --dry-run) dry=1 ;; *) echo "use: install.sh [--dry-run]" >&2; exit 2 ;; esac
here=$(dirname "$(readlink -f "$0")"); conf="$HOME/.config"; state="$HOME/.local/state/magellan"
backup="$state/backup-$(date +%Y%m%d-%H%M%S)"; list="$state/installed.txt"
parts=(magellan-dial magellan-slices magellan-windows magellan-level magellan-atlas)
hypr="$conf/hypr/hyprland.conf"; line='source = ~/.config/hypr/magellan.conf'

missing=()
for c in gcc wayland-scanner pkg-config python3 hyprctl noctalia fastfetch; do command -v "$c" >/dev/null || missing+=("$c"); done
if command -v pkg-config >/dev/null; then
  for l in wayland-client wayland-egl egl glesv2 gbm xkbcommon freetype2 fontconfig libjpeg libpulse cairo wayland-cursor pangocairo json-c glib-2.0; do pkg-config --exists "$l" || missing+=("lib:$l"); done
fi
if (( ${#missing[@]} )); then echo "Missing: ${missing[*]}  (see Requirements in README.md)"; (( dry )) || exit 1; fi

put() {   # put <file in the repository> <destination>
  if [ -e "$2" ] && cmp -s "$1" "$2"; then echo "  same     $2"; return; fi
  if [ -e "$2" ]; then echo "  replace  $2"; else echo "  new      $2"; fi
  (( dry )) && return
  if [ -e "$2" ] && ! grep -qxF "$2" "$list"; then mkdir -p "$backup$(dirname "$2")"; cp -pL "$2" "$backup$2"; fi
  mkdir -p "$(dirname "$2")"; cat "$1" > "$2.new"; if [ -x "$1" ]; then chmod 755 "$2.new"; fi
  mv "$2.new" "$(readlink -m "$2")"
  grep -qxF "$2" "$list" || echo "$2" >> "$list"
}

# The monitor requires a locally supplied image; never download or bundle it.
if [[ -r "${MAGELLAN_TUX_PNG:-$HOME/.conky/victorConky/LinuxLarge.png}" ]]; then
  parts+=(desktop-widget)
else
  echo "Optional native monitor: no local Tux PNG; skipping its build."
fi

old=0; [ -f "$conf/hypr/productivity.conf" ] && grep -q '^bind.*magellan-slices' "$conf/hypr/productivity.conf" && old=1
if (( ! dry )); then
  mkdir -p "$state"; touch "$list"
  work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
  cp -r "$here/config" "$work/"
  for p in "${parts[@]}"; do echo "Building $p"; bash "$work/config/$p/build.sh"; done      # built before anything is replaced
  from="$work/config"
else
  from="$here/config"; for p in "${parts[@]}"; do echo "Would build $p"; done
fi

echo "Files:"
while IFS= read -r -d '' f; do
  r=${f#"$from/"}
  case "$r" in */preview.png|*/test-power.c) continue ;; hypr-magellan.conf) continue ;; magellan-dial/dial.conf) [ -e "$conf/$r" ] && { echo "  keep     $conf/$r"; continue; } ;; esac
  put "$f" "$conf/$r"
done < <(find "$from" -type f -print0 | sort -z)

echo "Hyprland:"
if (( old )); then echo "  productivity.conf already has these shortcuts, so no wiring is added; check reference/hypr for new components"
else
  put "$from/hypr-magellan.conf" "$conf/hypr/magellan.conf"
  if [ ! -f "$hypr" ]; then echo "  no hyprland.conf found; add this line yourself: $line"
  elif grep -qxF "$line" "$hypr"; then echo "  already sourced"
  else
    echo "  add to $hypr: $line"
    (( dry )) || { mkdir -p "$backup$(dirname "$hypr")"; cp -pL "$hypr" "$backup$hypr"; if [ -n "$(tail -c1 "$hypr")" ]; then echo >> "$hypr"; fi; echo "$line" >> "$hypr"; hyprctl reload >/dev/null 2>&1 || true; }
  fi
fi
cat <<'T'

Left for you, because they change things you may have set yourself:
  Greeting        add near the top of ~/.bashrc:  source ~/.config/fastfetch/magellan.bash
                  and at the end:                 fastfetch
  Terminal look   make a new GNOME Terminal profile, then load terminal/magellan-profile.dconf into it (see README.md)
  Drop-down       hide its title bar:
                  DCONF_PROFILE=~/.config/magellan-drop/profile dconf write /org/gnome/terminal/legacy/headerbar "@mb false"
  btop            choose the theme "magellan" in its menu
  Lock screen     ~/.config/magellan-lock/on.sh    (undo: off.sh)
  Level/AC popup  ~/.config/magellan-level/on.sh   (undo: off.sh)
  Bar and popups  ~/.config/magellan-panels/on.sh  (undo: off.sh)
  Login screen    sudo ~/.config/magellan-login/login-on.sh  (undo: login-off.sh)
  Boot splash     optional separate boot/magellan/preflight.sh; see its README (never auto-installed)
  Noctalia        reference/noctalia/changed-keys.md
  Compass         ~/.config/magellan-dial/dial.conf  (position and GitHub name)
T
if (( dry )); then echo "Dry run: nothing was changed."; elif [ -d "$backup" ]; then echo "Backups: $backup"; fi

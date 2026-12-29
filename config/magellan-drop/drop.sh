#!/usr/bin/env bash
# Slides the drop-down terminal in or out. The first press starts it; closing its shell ends it.
set -u
id=org.magellan.Drop ws=magellan-drop dir=$(dirname "$(readlink -f "$0")")
run=${XDG_RUNTIME_DIR:-/tmp}/magellan-drop-${HYPRLAND_INSTANCE_SIGNATURE##*_}
exec 9>"$run.lock"; flock -n 9 || exit 0                       # a press while it is still starting is ignored, so there is never a second one
there() { hyprctl clients -j | grep -q "\"class\": \"$id\""; }
shown() { hyprctl monitors -j | grep -q "\"name\": \"special:$ws\""; }
if ! there; then
  # Same settings as the normal terminal, read live, with one difference kept in a separate file: no title bar.
  ( exec 9>&-; cd "$HOME"; DCONF_PROFILE=$dir/profile setsid -f /usr/libexec/gnome-terminal-server --app-id $id --name=$id >/dev/null 2>&1 </dev/null )
  for _ in {1..40}; do busctl --user status $id >/dev/null 2>&1 && break; sleep .02; done
  ( exec 9>&-; gnome-terminal --app-id $id --window --hide-menubar --working-directory="$HOME" >/dev/null 2>&1 )
  for _ in {1..150}; do there && break; sleep .02; done
  there || { notify-send "Drop-down terminal" "It did not start." 2>/dev/null; exit 1; }
  sleep .12                                                    # let the shell print its greeting before it slides in
  shown && exit 0
fi
hyprctl -q dispatch togglespecialworkspace $ws

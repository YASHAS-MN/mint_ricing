#!/usr/bin/env bash
set -euo pipefail
config="$HOME/.config/hypr/hyprland.conf"
[[ -f "$config" ]] || { echo "No Hyprland configuration found." >&2; exit 1; }
# Remove only our own marked block. Leave all other edits and files alone.
python3 - "$config" <<'PY'
from pathlib import Path
import sys, time
p = Path(sys.argv[1])
s = p.read_text()
block = "\n# MAGELLAN Shortcut Atlas\nsource = ~/.config/magellan-atlas/atlas.conf\n"
if block in s:
    backup = p.with_name(p.name + ".backup-atlas-uninstall-" + time.strftime("%Y%m%d-%H%M%S"))
    with backup.open("x") as f:
        f.write(s)
    p.write_text(s.replace(block, "", 1))
    print("Removed Atlas source; backup:", backup)
elif "magellan-atlas" in s:
    sys.exit("Atlas reference was customized; refusing automatic removal.")
else:
    print("Atlas source is not present.")
PY
hyprctl reload
echo "Atlas keybinding removed. Installed files kept in ~/.config/magellan-atlas for manual removal or reuse."

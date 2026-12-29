#!/usr/bin/env bash
# Run with: sudo ~/.config/magellan-login/login-on.sh
# Gives Mint's own login screen (slick-greeter) the compass background and violet colours.
# Only two things change: one picture is added and /etc/lightdm/slick-greeter.conf is replaced (the old one is kept).
set -euo pipefail
[ "$(id -u)" -eq 0 ] || { echo "Please run this with sudo." >&2; exit 1; }
here=$(dirname "$(readlink -f "$0")"); conf=/etc/lightdm/slick-greeter.conf; keep=$conf.before-magellan; pics=/usr/share/backgrounds/magellan
[ -x /usr/sbin/slick-greeter ] || { echo "This is not the login screen this was made for (slick-greeter). Nothing changed." >&2; exit 1; }
[ "$(head -c 8 "$here/background.png" | od -An -tx1 | tr -d ' \n')" = 89504e470d0a1a0a ] || { echo "background.png is not a PNG picture. Nothing changed." >&2; exit 1; }
python3 -I - "$here/slick-greeter.conf" <<'P' || { echo "The new settings are not valid. Nothing changed." >&2; exit 1; }
import configparser, os, sys
c = configparser.ConfigParser(); c.read(sys.argv[1]); g = c["Greeter"]
assert c.sections() == ["Greeter"] and g["background"] == "/usr/share/backgrounds/magellan/login.png"
assert os.path.isdir("/usr/share/themes/" + g["theme-name"]) and os.path.isdir("/usr/share/icons/" + g["cursor-theme-name"])
P
if [ ! -e "$keep" ] && [ ! -e "$keep.none" ]; then if [ -e "$conf" ]; then cp -p "$conf" "$keep"; else touch "$keep.none"; fi; fi
install -d -m 755 "$pics"; install -m 644 "$here/background.png" "$pics/login.png"
install -m 644 "$here/slick-greeter.conf" "$conf.new"; mv "$conf.new" "$conf"
echo "Done. You will see it the next time you log out or restart."
echo "To undo: sudo $here/login-off.sh"

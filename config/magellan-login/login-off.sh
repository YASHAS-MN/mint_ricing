#!/usr/bin/env bash
# Run with: sudo ~/.config/magellan-login/login-off.sh
# Puts Mint's login screen back exactly as it was.
set -euo pipefail
[ "$(id -u)" -eq 0 ] || { echo "Please run this with sudo." >&2; exit 1; }
conf=/etc/lightdm/slick-greeter.conf; keep=$conf.before-magellan
if [ -e "$keep" ]; then mv "$keep" "$conf"; elif [ -e "$keep.none" ]; then rm -f "$conf" "$keep.none"; else echo "The compass login screen is not on."; exit 0; fi
rm -f /usr/share/backgrounds/magellan/login.png; rmdir /usr/share/backgrounds/magellan 2>/dev/null || true
echo "Your old login screen is back."

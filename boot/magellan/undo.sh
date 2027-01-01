#!/usr/bin/env bash
set -Eeuo pipefail
source "$(dirname -- "$0")/common.sh"
[[ $EUID == 0 && ${1:-} == --apply && $# == 1 ]] || die 'Use sudo bash undo.sh --apply.'
exec 9>/run/lock/magellan-boot.lock
flock -n 9 || die 'Another Magellan operation is running.'
[[ -f $STATE/kernel && $(cat "$STATE/kernel") == "$K" ]] || die 'Kernel differs from original installation; do not restore an old initramfs blindly.'
[[ -f $STATE/installed.sha256 && $(sha "$IMG") == "$(cat "$STATE/installed.sha256")" ]] || die 'Initramfs has changed since install. Stop and rebuild the stock theme instead of restoring a stale image.'
[[ -f $STATE/original.img && $(sha "$STATE/original.img") == "$(cat "$STATE/original.sha256")" ]] || die 'Original backup is unavailable or invalid.'
[[ $(alt_value) == "$THEME" ]] || die 'Selected theme changed independently; stop rather than overwrite it.'
trap 'echo "Undo did not finish. Do not reboot until the stock theme and boot image have been verified. Backup remains at $STATE." >&2' ERR
update-alternatives --remove default.plymouth "$THEME"
restore_alternative
restore_image
rm -rf -- "$DEST"
# Retain original backup under a unique archived path (not silently deleted).
archived="$STATE-restored-$(date +%Y%m%d-%H%M%S)"
[[ ! -e $archived ]]
mv -- "$STATE" "$archived"
sync
echo "Original boot image and theme verified and restored. Backup: $archived"

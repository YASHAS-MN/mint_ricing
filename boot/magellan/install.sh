#!/usr/bin/env bash
set -Eeuo pipefail
source "$(dirname -- "$0")/common.sh"
[[ $EUID == 0 ]] || die 'Run only after visual approval, with sudo bash install.sh --apply.'
[[ ${1:-} == --apply ]] || die 'Explicit --apply is required. Run bash preflight.sh first.'
[[ $# == 1 ]] || die "No additional arguments are needed."
exec 9>/run/lock/magellan-boot.lock
flock -n 9 || die 'Another Magellan operation is running.'
check
# Backup is created before any system theme change; never reuse an old backup.
install -d -m 700 "$STATE"
printf '%s\n' "$K" > "$STATE/kernel"
alt_value > "$STATE/previous-theme"
alt_status > "$STATE/previous-mode"
cp -p -- "$IMG" "$STATE/original.img"
cmp -s "$IMG" "$STATE/original.img" || die 'Backup verification failed; no theme or initramfs change made.'
sha "$STATE/original.img" > "$STATE/original.sha256"
sync
changed=0
touched=0
committed=0
rollback() {
    local rc=$? ok=1
    trap - EXIT INT TERM
    if (( committed )); then return 0; fi
    set +e
    if (( changed )); then
        update-alternatives --remove default.plymouth "$THEME" || ok=0
        restore_alternative || ok=0
    fi
    if (( touched )); then restore_image || ok=0; fi
    if (( ok )); then
        if (( changed )); then rm -rf -- "$DEST" || ok=0; fi
    fi
    if (( ok )); then
        echo "Rollback verified; original boot image and theme retained. Backup: $STATE" >&2
    else
        echo "ROLLBACK INCOMPLETE. Do NOT reboot. Backup retained at $STATE; seek recovery help." >&2
    fi
    exit "${rc:-1}"
}
trap rollback EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
changed=1
install -d -m 755 "$DEST"
for f in "${files[@]}"; do install -m 644 -- "$HERE/theme/$f" "$DEST/$f"; done
if [[ $MESSAGE_API != SetDisplayMessageFunction ]]; then
    sed -i 's/Plymouth.SetDisplayMessageFunction(/Plymouth.SetMessageFunction(/' "$DEST/magellan.script"
fi
update-alternatives --install "$LINK" default.plymouth "$THEME" 150
update-alternatives --set default.plymouth "$THEME"
[[ $(alt_value) == "$THEME" ]] || die 'Could not select Magellan.'
touched=1
update-initramfs -u -k "$K"
verify_image || die 'New initramfs is missing required files.'
sha "$IMG" > "$STATE/installed.sha256"
sync
committed=1
echo "Installed for $K only. Original initramfs retained at $STATE/original.img."
echo 'Archive checks passed, but boot rendering is not yet tested. Older kernel was not rebuilt.'
echo "Undo: sudo bash $HERE/undo.sh --apply"

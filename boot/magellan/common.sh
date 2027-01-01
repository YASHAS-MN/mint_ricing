#!/usr/bin/env bash
# Shared helpers. All system paths are explicit; no GRUB or kernel edits.
DEST=/usr/share/plymouth/themes/magellan
LINK=/usr/share/plymouth/themes/default.plymouth
THEME=$DEST/magellan.plymouth
STATE=/var/backups/magellan-boot-v4
K=$(uname -r)
IMG=/boot/initrd.img-$K
HERE=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
files=(magellan.plymouth magellan.script name.png compass.png)
die() { printf 'ERROR: %s\n' "$*" >&2; exit 1; }
sha() { sha256sum -- "$1" | awk '{print $1}'; }
alt_query() { update-alternatives --query default.plymouth; }
alt_value() { alt_query | sed -n 's/^Value: //p'; }
alt_status() { alt_query | sed -n 's/^Status: //p'; }
restore_alternative() {
    local old mode
    old=$(cat "$STATE/previous-theme") || return 1
    mode=$(cat "$STATE/previous-mode") || return 1
    if [[ $mode == auto ]]; then
        update-alternatives --auto default.plymouth || return 1
    else
        update-alternatives --set default.plymouth "$old" || return 1
    fi
    [[ $(alt_value) == "$old" && $(alt_status) == "$mode" ]]
}
restore_image() {
    local tmp
    [[ -f $STATE/original.img ]] || return 1
    [[ $(sha "$STATE/original.img") == "$(cat "$STATE/original.sha256")" ]] || return 1
    tmp=$(mktemp "/boot/.magellan-restore-$K.XXXXXX") || return 1
    if cp -p -- "$STATE/original.img" "$tmp" && cmp -s "$STATE/original.img" "$tmp" && sync "$tmp" && mv -fT -- "$tmp" "$IMG" && sync && cmp -s "$STATE/original.img" "$IMG"; then
        return 0
    fi
    rm -f -- "$tmp"
    return 1
}
verify_image() {
    local inventory f path
    inventory=$(lsinitramfs "$IMG") || return 1
    for f in "${files[@]}"; do
        path="${DEST#/}/$f"
        grep -Fx -- "$path" <<< "$inventory" >/dev/null || grep -Fx -- "./$path" <<< "$inventory" >/dev/null || { echo "Missing $path" >&2; return 1; }
    done
    grep -E '(^|/)plymouth/script\.so$' <<< "$inventory" >/dev/null || return 1
    grep -E '^(\./)?init$' <<< "$inventory" >/dev/null
}
check() {
    local c f plugin symbols value mode need avail d older
    for c in update-initramfs lsinitramfs update-alternatives strings sha256sum flock find df awk cmp sync stat install; do
        command -v "$c" >/dev/null || die "Missing program: $c"
    done
    [[ -f $IMG && ! -L $IMG ]] || die "Current initramfs is absent or a symlink: $IMG"
    older=0
    for f in /boot/initrd.img-*; do
        [[ -f $f && $f != "$IMG" && -f /boot/vmlinuz-${f##*/initrd.img-} ]] && older=1
    done
    (( older )) || die "No separate kernel/initramfs fallback found."
    [[ ! -e $DEST && ! -L $DEST ]] || die "Existing Magellan theme found. Do not overwrite it; inspect or uninstall first."
    [[ ! -e $STATE && ! -L $STATE ]] || die "Existing transaction/backup found. Inspect $STATE before proceeding."
    value=$(alt_value); mode=$(alt_status)
    [[ -n $value && -f $value && $(readlink -f "$LINK") == "$value" && ( $mode == auto || $mode == manual ) ]] || die "Cannot verify the currently selected Plymouth theme."
    plugin=$(find /usr/lib -type f -path '*/plymouth/script.so' -print -quit)
    [[ -n $plugin ]] || die "Plymouth script plugin is missing."
    symbols=$(strings "$plugin")
    for c in SetRefreshFunction SetDisplayPasswordFunction SetDisplayQuestionFunction SetDisplayNormalFunction SetHideMessageFunction; do
        grep -E "(^|[.])$c$" <<< "$symbols" >/dev/null || die "Installed plugin does not expose $c; inspect compatibility before installing."
    done
    if grep -E "(^|[.])SetDisplayMessageFunction$" <<< "$symbols" >/dev/null; then
        MESSAGE_API=SetDisplayMessageFunction
    elif grep -E "(^|[.])SetMessageFunction$" <<< "$symbols" >/dev/null; then
        MESSAGE_API=SetMessageFunction
    else
        die "No recognized Plymouth message callback."
    fi
    for f in "${files[@]}"; do [[ -s $HERE/theme/$f ]] || die "Missing asset: $f"; done
    need=$(( $(stat -c %s "$IMG") / 1024 * 3 + 51200 ))
    for d in /boot /var; do
        avail=$(df -Pk "$d" | awk 'NR==2 {print $4}')
        [[ $avail =~ ^[0-9]+$ ]] && (( avail > need )) || die "Insufficient space on $d."
    done
    printf 'Kernel: %s\nStock theme: %s (%s)\nPlugin: %s\nMessage callback: %s\nFallback kernel image present.\n' "$K" "$value" "$mode" "$plugin" "$MESSAGE_API"
}

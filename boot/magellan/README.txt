MAGELLAN BOOT SCREEN — minimal typography revision

VISUAL
Original final illuminated compass and lavender MAGELLAN title, both reduced
to 75% of V5 size. No slogan, animation or fade. Black background retained.
The same static design is used for boot and shutdown.

PREVIEW
The two PNG assets may be viewed without system changes.
Native Plymouth loads one small compass PNG and one title PNG. No sleep,
new service, permanent daemon, or forced minimum splash time.

UPGRADING FROM V5
First use the existing V5 undo.sh --apply (same kernel and unchanged initramfs
only). This verifies and restores the exact stock initramfs, archiving its
backup. Do not reboot between undo and the V6 installation. Then follow the
V6 preflight and install instructions below. Stop on any error.

INSTALLATION (only after read-only checks and visual approval)
  cd magellan-boot
  bash preflight.sh
Review this output and confirm the GRUB older-kernel entry is accessible.
Only after approval:
  sudo bash install.sh --apply

The installer registers the custom Plymouth theme and rebuilds only the running
kernel's initramfs using the distro updater. It does not edit GRUB, kernel
parameters or the older kernel image. Distro updater hooks run normally.
The current image is backed up and byte-checked before the rebuild. It checks
the rebuilt archive for theme assets, plugin and init; this does NOT prove
successful boot or prompt rendering. The owner successfully booted this V6 theme on the target laptop. Other systems and password prompts are not verified.
Existing Magellan installs/transactions are refused instead of overwritten.

UNDO (same kernel and unchanged installed initramfs only)
  sudo bash undo.sh --apply
It restores the previous alternatives mode and exact original initramfs.
If system updates changed the initramfs, it refuses to restore a stale image.
Do not delete backups until the original and new boot have been tested.
If install/undo reports incomplete rollback, do NOT reboot until resolved.

FALLBACK
For a boot splash problem, use Esc to show boot details, or select the
untouched older kernel in GRUB Advanced options. Do not assume Esc opens GRUB.
Backup is /var/backups/magellan-boot-v4/original.img.
The recorded kernel, previous-theme, previous-mode and original.sha256
are in the same directory. If you boot via the older kernel, do not run undo
blindly: it deliberately refuses a kernel mismatch. Restore the newer
kernel's saved image only after confirming matching version/hash and
restoring the original theme selection. No automatic recovery is guaranteed.

BENCHMARK
Before and after on the same hardware, compare at least three cold starts:
  systemd-analyze time
Measure initramfs size with ls -lh /boot/initrd.img-$(uname -r).
Decoded compass pixels ~0.72 MiB at 32 bits/pixel, before other renderer
allocations; measured Plymouth CPU/RAM and timing are not yet available.

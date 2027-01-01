# MAGELLAN native monitor

The owner now runs the C/Cairo/Wayland implementation at `~/.config/desktop-widget/magellan-monitor`, replacing the Python/GTK original. The 338 × 630 hexagon layout, two-second refresh, translucent fills, fonts and click-through behavior are preserved.

Build with `bash build.sh`. This uses Cairo and Wayland development headers and the sibling dial's protocol (or `MAGELLAN_LAYER_XML`). Supply your own existing Tux PNG at `~/.conky/victorConky/LinuxLarge.png` or set `MAGELLAN_TUX_PNG` to its path for both build and runtime. The asset and Zekton/Chinacat fonts are not distributed. The original PNG is cropped directly; a different PNG may not match. The generated preview is local only.

The root installer builds the monitor if the asset is available, otherwise skips its binary. The combined Hyprland config only launches it when executable. Existing installations keep their own wiring. Log out/in to activate changed startup commands.

The old Python implementation is in `reference/legacy/widget.py`. The optional `trial.py` is the historical A/B trial helper, intended for a machine still running that Python widget with its original startup config; it is not a migration or permanent installer. Do not run its start/restore commands on the current native setup. See `docs/BENCHMARKS.md` for measured results.

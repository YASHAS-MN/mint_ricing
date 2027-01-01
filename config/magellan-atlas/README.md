# MAGELLAN Shortcut Atlas

A native, on-demand Wayland layer-shell shortcut reference. It reads active bindings from `hyprctl binds -j` once when opened. It does not execute, change, or capture system shortcuts. No daemon, polling loop, autostart, Qt, GTK, Electron or GPU context. Cairo draws via shared memory; Pango handles fonts, json-c reads bindings, and xkbcommon handles keyboard input. The overlay has a translucent panel (no compositor blur rule is added).

## Build and trial
Use the existing layer-shell protocol from MAGELLAN's dial, slices, windows or level component. An alternate XML may be provided through `MAGELLAN_LAYER_XML`. The normal Wayland development packages provide xdg-shell XML and the cursor library.

```bash
bash build.sh
./magellan-atlas
```

Escape closes the overlay. Type to filter; Tab/Shift+Tab selects category, arrows or mouse wheel scroll, Page Up/Down moves by page, Ctrl+U clears the search. Click categories or the close button. Super+/ closes when delivered to the overlay or by launching a second instance. The latter requests the first instance to exit through a per-user, per-session local socket. Keyboard input is for search and navigation only; actual shortcuts remain managed by Hyprland.

```bash
./magellan-atlas --dump
./magellan-atlas --query 'Super + 5' --dump
./magellan-atlas --render preview-live.png
```

The model groups related shortcuts and displays all chord aliases. The complete numbered workspace range is condensed only if all ten corresponding bindings exist. Descriptions from Hyprland override the built-in name mapping; unknown commands appear as their command/dispatcher. Submaps remain separate and explicitly labeled. Search matches both friendly labels and actual command/keys, including the compressed workspace numbers. Modifier aliases use the Hyprland mask values. On this version, super-key-only release bindings are displayed as Super. Very long action labels may be truncated visually; --dump always shows the full text.

## Install
The root MAGELLAN installer builds and copies this component on fresh installations. On an existing setup, build here, copy the component (including the binary) to `~/.config/magellan-atlas`, check for a Super+/ conflict, and source `atlas.conf` once in Hyprland. Do not add a duplicate source if the root installer already manages it.

## Limits
Primary target: current 1920×1080 MAGELLAN setup, Hyprland 0.53.3. The requested panel size adjusts to the focused monitor's logical dimensions; tiny outputs (<590×440 panel) are not supported. Wayland keyboard focus is exclusive while open. If a compositor prevents the regular global bind during its focus, the local Super+/ handling also closes the panel; Escape always closes when keyboard focus is provided. Search uses the current keymap without an IME or key-repeat implementation. No idle process remains while closed. RAM while open needs measurement on the target machine.

## Verification status
The model and Cairo/Pango renderer were exercised with the supplied 87-binding snapshot (45 grouped actions), including numbered workspace searches, category switching, empty results, and UTF-8 backspace. The installer/uninstaller were tested using a mock Hyprland command and temporary home directory, including a conflicting key. A screenshot of the offline renderer is provided as design-preview.png. The owner built and used the Wayland client on Hyprland. No second-machine install has been verified.

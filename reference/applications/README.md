# Obsidian workaround (optional)
Only if native Wayland rendering leaves caret trails on Hyprland 0.53.3:
after closing Obsidian, copy the desktop entry to
~/.local/share/applications/md.obsidian.Obsidian.desktop, backing up any
existing override first. It launches the /opt/Obsidian installation via XWayland.
This fixed the owner's issue without changing global damage tracking or
hiding the desktop widgets. Other installation paths require adapting Exec.
To undo, restore the previous local override (or remove the new override).
Not installed automatically.

# Magellan desktop

A quiet, see-through Hyprland desktop built around a compass. Everything opens with one shortcut and leaves nothing running when it closes, except the compass itself.

| Part | Folder | What it is |
| --- | --- | --- |
| Greeting | `config/fastfetch` | Compass and system facts when a terminal opens; picks a layout that fits the width |
| Wallpaper slices | `config/magellan-slices` | Slanted strips of all your wallpapers, with colour filters and search (C, OpenGL ES) |
| Window switcher | `config/magellan-windows` | The same slices with live windows, on Alt+Tab |
| Drop-down terminal | `config/magellan-drop` | A normal GNOME Terminal that slides in from the top |
| Compass dial | `config/magellan-dial` | Home-screen widget with four faces: your day, screen time, code, music (C, drawn on the CPU) |
| Lock screen | `config/magellan-lock` | The compass on Noctalia's own lock screen |
| Volume and brightness | `config/magellan-level` | A small compass that appears when a level changes, instead of a slider (C) |
| Bar and popups | `config/magellan-panels` | Violet colours for Noctalia, and soft blur behind its popups only |
| Logo | `config/magellan-logo` | The compass star, for the bar and the dock |
| Login screen | `config/magellan-login` | Optional: a still compass behind Mint's own login box. Needs sudo, so it is never installed for you |
| btop theme | `config/btop/themes` | Matching colours |
| Terminal look | `terminal/magellan-profile.dconf` | One GNOME Terminal profile |
| Shortcuts | `config/hypr-magellan.conf` | All of the wiring, in one file |
| Reference | `reference/` | The full Hyprland files these run in, and the few Noctalia keys that changed. Not installed |

## Shortcuts

| Keys | Action |
| --- | --- |
| Super+W | Wallpaper slices. `/` searches names and folders, Enter sets, Esc closes |
| Alt+Tab, Alt+Shift+Tab | Window slices, held like a normal switcher |
| Super+Tab, Super+` | Drop-down terminal |
| Super+N, or scroll on the compass | Next face |
| Super+Shift+S | Select an area; it goes to the clipboard |

## Requirements

Built and used with these versions; others are untested.

- Linux Mint 27, Hyprland 0.53.3, Noctalia 5.8.0, a 1920x1080 screen at 144 Hz
- gcc 15.2, wayland-scanner, pkg-config, wayland-protocols
- Development files for wayland, EGL, GLES, gbm, xkbcommon, freetype2, fontconfig, libpulse and libjpeg (on Mint: `libwayland-dev libegl-dev libgles-dev libgbm-dev libxkbcommon-dev libfreetype-dev libfontconfig-dev libjpeg-turbo8-dev libpulse-dev`). HarfBuzz and libsystemd are used without their development files
- Python 3.14 with Pillow 12.1, fastfetch 2.57, GNOME Terminal 3.58, cava, curl
- Fonts: Zekton (compass text), FiraCode Nerd Font (terminal). Neither is included

## Install

```bash
./install.sh --dry-run
```

shows every step and changes nothing. Then:

```bash
./install.sh
```

It builds first, backs up each file it replaces to `~/.local/state/magellan/`, never uses sudo, and ends with a short list of steps it leaves to you.

Terminal look: make a new profile in GNOME Terminal, find its id with `dconf list /org/gnome/terminal/legacy/profiles:/`, then:

```bash
dconf load /org/gnome/terminal/legacy/profiles:/:PROFILE-ID/ < terminal/magellan-profile.dconf
```

## Uninstall

```bash
./uninstall.sh --dry-run
```

```bash
./uninstall.sh
```

Restores what was replaced. Removed files are kept in a dated folder.

## Privacy

The screen-time face stores app names and seconds per day in `~/.local/share/magellan-dial`, never window titles. `magellan-dial tracking off` stops it, `magellan-dial delete-data` erases it. The code face fetches one public GitHub page, at most hourly, and only when you set a name.

## License

None chosen yet, so by default others may look but not reuse. The two-line choice is the owner's: MIT is common for desktop setups. The protocol files in `src/*.xml` carry their own licenses.

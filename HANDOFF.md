# Handoff for the next assistant

Read this and AGENTS.md before suggesting or changing anything. The 2027-01-01 live consolidation includes the native monitor, Atlas, charger event popup and V6 boot splash.

## The owner's design rules

- Minimal, premium, room to breathe, partial transparency. Apple's way of thinking, not a copy of its look.
- **These are deliberate; do not "fix" them:** tiny gaps, almost invisible borders with no colour, a see-through terminal **without blur** so the hexagon system monitor on the home screen shows through it. The hexagon monitor itself is intentional.
- **The terminal greeting is frozen.** Do not touch it unless asked.
- One key away, gone when finished. Nothing should run at rest unless it has to.
- The keyboard is 65%: no F keys and no grave/tilde. Never put a new shortcut only on those.
- No pasted-in pictures inside widgets ("feels like a sticker"). Draw everything in one family: glass hexagon, fine ticks, thin arcs.
- Works best: a short menu of concrete options, a real preview, one thing at a time, always an undo.

Colours: violet `#C4B2FF`, ice blue `#8CC9FF`, gold `#FFBA6B`, soft white `#CCD6E6`, glass `#090D16` at about 78%.

## Declined, do not offer again

Focus mode on the compass, a flute tuner, larger gaps, coloured borders, terminal blur, album art in the compass, custom sounds (usually muted), and time-based wallpaper rotation (the wallpaper scroller is preferred).

## How each part works

- **Shortcuts:** on the owner's machine they are spread over `productivity.conf` and `cinnamon-keybindings.conf` (copies in `reference/hypr`). `config/hypr-magellan.conf` is the same wiring in one file for a fresh install; `install.sh` skips it when the old wiring is present.
- **Wallpaper slices:** `index.py` makes small previews and a colour for each image in `~/.cache/magellan-slices`, including subfolders, in natural order. `slices.c` is a layer-shell overlay in OpenGL ES. It sets the wallpaper with `noctalia msg wallpaper-set`. A second press closes it. `--test` measures without taking the keyboard, `--shot` renders off screen.
- **Window switcher:** the same look; live pictures come from Hyprland's toplevel-export protocol. `icons.py` finds app icons.
- **Drop-down:** a separate GNOME Terminal server with its own app id on a Hyprland special workspace. Its own small dconf database, `magellandrop`, is meant to hide the title bar: `DCONF_PROFILE=~/.config/magellan-drop/profile dconf write /org/gnome/terminal/legacy/headerbar '@mb false'`. The installer does not do this step.
- **Dial:** one C file, a 420 px shared-memory surface on the bottom layer, no GPU context. It wakes once a minute, or when music, windows or signals change. Music bars come from cava, only while something plays and the dial is visible. Position and GitHub name are in `dial.conf`.
- **Lock screen:** `switch.py` edits only the `lockscreen*` sections of Noctalia's settings and adds a local widget plugin. Noctalia still does the locking and the password check. `draw.py` makes the pictures from the dial's look.
- **Volume and brightness:** `magellan-level` sleeps on PulseAudio events and the kernel's backlight events, so it catches keys, knobs, the bar and apps. It has no surface while hidden, ignores other outputs and the first 3 seconds after login. `on.sh` turns off only `osd.kinds.volume_output` and `osd.kinds.brightness` in Noctalia (`osd.kinds.volume` must stay on: it also carries the microphone popup). `off.sh` restores both. The user has approved the design and tested the charger addition. It uses the existing event loop and the same compass with gold on connection and lavender on disconnection; no extra daemon or polling loop. `test-power.c` tests adapter transitions and duplicate suppression.
- **Bar and popups:** `magellan-panels/on.sh` installs the colour scheme (`~/.config/noctalia/palettes/Magellan.json`), applies `look.tsv` key by key and saves the old values to `before.json`; `off.sh` restores them. Popups float instead of being attached, because attached ones inherit the bar's transparency. Blur is a Hyprland layer rule for `noctalia-panel` only; the bar, dock and windows keep theirs.
- **Login screen:** slick-greeter, one picture and one config file. It cannot show a moving compass. The owner has installed the custom login and lock screen. Do not propose them as new projects.
- **Noctalia:** see `reference/noctalia/changed-keys.md`.

## Known limits

- Everything is laid out for one 1920x1080 screen; the lock screen is written for output `eDP-1`.
- The dial's code face reads GitHub's public page, which may change; it then keeps the last good data.
- The native monitor is now in `config/desktop-widget`; the owner runs its C binary on login. Preserve the Tux crop, fonts, layout and click-through. The user-supplied Tux image is not included. The Python original remains a reference.
- `install.sh` was tested in an empty home folder with stand-ins for Hyprland and Noctalia, not on a second real computer.
- The volume compass has not been tested across a login, a sound server restart, or with an external monitor's own brightness.
- The owner uses the custom login screen; other hardware remains untested.
- Not pressed by hand by the assistant that built them: Super+Tab and Super+Shift+S.

## Final additions and wiring

- Atlas: `config/magellan-atlas`, Super+/, reads active bindings once per open. User built and used it; no resident daemon. Existing layer blur settings are unchanged.
- Static Plymouth V6: `boot/magellan`, smaller graphic and elegant MAGELLAN wordmark, no slogan, animation or artificial delay. Owner confirmed boot; repeat flash during display handoff remains accepted. Keep the original backup, and never apply or undo automatically. No GRUB changes.
- Obsidian: optional XWayland desktop entry in `reference/applications`; this solved the native Wayland cursor artifact without global damage tracking changes.
- Terminal screentime: reference script uses Noctalia's state, not the old disabled tracker. The dial has its own separate tracker.
- Keep the repository current using AGENTS.md and the maintenance script. The checkout is not the live config. Update portable templates, not personal settings.
- PhoneBox is a separate personal program and is not distributed. The native monitor's asset must be furnished locally. Resource measurements are in docs/BENCHMARKS.md.

#!/usr/bin/env python3
# Turns app icons into small raw pictures for the switcher. Stores icons only, never window contents.
import os, re, sys
import gi
gi.require_version("Gtk", "3.0"); gi.require_version("Gdk", "3.0")
from gi.repository import Gio, Gtk, GdkPixbuf
out = os.path.expanduser("~/.cache/magellan-windows"); os.makedirs(out, 0o700, exist_ok=True)
theme = Gtk.IconTheme(); theme.set_custom_theme(Gio.Settings.new("org.gnome.desktop.interface").get_string("icon-theme"))
def safe(c): return re.sub(r"[^a-z0-9._-]", "_", c.lower())[:60]
def save(cls, icon):
    info = theme.lookup_by_gicon(icon, 128, Gtk.IconLookupFlags.FORCE_SIZE) if icon else None
    if not info: return False
    p = info.load_icon().scale_simple(128, 128, GdkPixbuf.InterpType.BILINEAR)
    if not p.get_has_alpha(): p = p.add_alpha(False, 0, 0, 0)
    b, s = p.get_pixels(), p.get_rowstride(); f = os.path.join(out, safe(cls) + ".rgba")
    with open(f + ".new", "wb") as h: h.write(b"".join(b[y * s:y * s + 512] for y in range(128)))
    os.replace(f + ".new", f); return True
apps = [a for a in Gio.AppInfo.get_all() if a.get_id()]
want = {}
for a in sorted(apps, key=lambda a: not a.should_show(), reverse=True):      # visible apps win over hidden ones
    exe = os.path.basename((a.get_executable() or "").strip('"'))
    if exe and exe not in ("env", "sh", "bash", "flatpak", "python3"): want[safe(exe)] = a
for a in apps: want[safe(a.get_id()[:-8])] = a; want[safe(a.get_id()[:-8].split(".")[-1])] = want.get(safe(a.get_id()[:-8].split(".")[-1]), a)
for a in apps:
    w = a.get_startup_wm_class()
    if w: want[safe(w)] = a
if len(sys.argv) > 1:
    c = safe(sys.argv[1]); a = want.get(c)
    if not (a and save(c, a.get_icon())): save(c, Gio.ThemedIcon.new_from_names([c, "application-x-executable"]))
else:
    n = 0
    for c, a in want.items():
        try: n += save(c, a.get_icon())
        except Exception: pass
    print(n, "icons")

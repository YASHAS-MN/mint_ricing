#!/usr/bin/env python3
"""Puts the compass on Noctalia's lock screen (on) or gives back the lock screen from before (off).
Noctalia keeps doing the locking and the password check. Only these settings change: how the lock screen looks,
which widgets it shows, and one local widget folder."""
import os, re, shutil, subprocess, sys, time, tomllib
here = os.path.dirname(os.path.abspath(__file__)); saved = os.environ.get("MAGELLAN_LOCK_SAVED", here + "/before.toml")
conf = os.environ.get("NOCTALIA_STATE_HOME", os.path.expanduser("~/.local/state")) + "/noctalia/settings.toml"
MINE = re.compile(r"\s*\[\[?\s*lockscreen(_widgets)?\s*[\].]")
def msg(*a): return subprocess.run(["noctalia", "msg", *a], capture_output=True, text=True)
def parts(text):                                              # split into blocks, one per [section]; returns (others, lock screen blocks)
    rest, lock = [], []
    for b in re.split(r"(?m)^(?=[ \t]*\[)", text): (lock if MINE.match(b) else rest).append(b)
    return "".join(rest), "".join(lock)
def write(text, others):
    new = tomllib.loads(text); assert {k: v for k, v in new.items() if not k.startswith("lockscreen")} == others, "other settings would change"
    t = conf + ".magellan"; shutil.copymode(conf, open(t, "w").name); open(t, "w").write(text); os.replace(t, conf)
def widget(name, kind, out, x, y, w, h, **s):
    q = lambda v: str(v).lower() if isinstance(v, bool) else '"%s"' % v if isinstance(v, str) else str(float(v))
    b = dict(type=kind, output=out, cx=x, cy=y, box_width=w, box_height=h, placement_width=1920, placement_height=1080, rotation=0)
    return '\n[lockscreen_widgets.widget."%s"]\n' % name + "".join("%s = %s\n" % (k, q(v)) for k, v in b.items()) + '\n[lockscreen_widgets.widget."%s".settings]\n' % name + "".join("%s = %s\n" % (k, q(v)) for k, v in s.items())
def on(out):
    text = open(conf).read(); rest, lock = parts(text)
    if "compass-face" in lock: sys.exit("The compass is already on.")
    shutil.copy2(conf, conf + ".backup-" + time.strftime("%Y%m%d-%H%M%S")); open(saved, "w").write(lock or "# nothing was set\n")
    r = msg("plugins", "source", "add", "magellan", "path", here + "/plugins"); r2 = msg("plugins", "enable", "magellan/compass")
    if r2.returncode or "error" in (r2.stdout + r2.stderr): msg("plugins", "source", "remove", "magellan"); sys.exit("Noctalia did not accept the widget: " + r.stdout + r.stderr + r2.stdout + r2.stderr)
    time.sleep(.8); text = open(conf).read(); rest, _ = parts(text); box = "lockscreen-login-box@" + out
    new = rest.rstrip("\n") + '\n\n[lockscreen]\nblur_intensity = 0.0\ntint_intensity = 0.0\ntransition = [ "fade" ]\ntransition_duration = 300.0\n\n[lockscreen_widgets]\nenabled = true\nschema_version = 2\nwidget_order = [ "compass-face", "compass-needle", "compass-hexagon", "compass-text", "%s" ]\n' % box
    for n, k, z in ("face", "magellan/compass:face", 525), ("needle", "magellan/compass:needle", 525), ("text", "magellan/compass:center", 118): new += widget("compass-" + n, k, out, 960, 540, z, z, background=False)
    new += widget("compass-hexagon", "sticker", out, 960, 540, 525, 525, background=False, image_path=here + "/plugins/compass/img/center.png")
    new += widget(box, "login_box", out, 960, 866, 340, 60, layout="compact", background_opacity=0.0, background_radius=12, input_opacity=.85, input_radius=12, center_password_text=True, show_caps_lock=True,
                  show_keyboard_layout=False, show_login_button=False, show_media=False, show_media_controls=False, show_password_reveal=False, show_session_buttons=False, show_unlock_hint=False, show_weather=False)
    write(new, {k: v for k, v in tomllib.loads(text).items() if not k.startswith("lockscreen")}); msg("config-reload"); print("The compass is on your lock screen. Undo: ~/.config/magellan-lock/off.sh")
def off():
    if not os.path.exists(saved): sys.exit("The compass is not on.")
    msg("plugins", "disable", "magellan/compass"); msg("plugins", "source", "remove", "magellan"); time.sleep(.8)
    text = open(conf).read(); rest, _ = parts(text); write(rest.rstrip("\n") + "\n\n" + open(saved).read(), {k: v for k, v in tomllib.loads(text).items() if not k.startswith("lockscreen")})
    msg("config-reload"); os.rename(saved, saved + ".used"); print("Your lock screen is back to how it was.")
if __name__ == "__main__": on(sys.argv[2] if len(sys.argv) > 2 else "eDP-1") if sys.argv[1:2] == ["on"] else off()

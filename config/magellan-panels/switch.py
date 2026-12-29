#!/usr/bin/env python3
"""Violet bar and popups for Noctalia: on.sh applies look.tsv and the Magellan colours, off.sh puts every changed value back."""
import json, os, re, shutil, subprocess, sys, time
here = os.path.dirname(os.path.abspath(__file__)); home = os.path.expanduser("~"); conf = os.environ.get("XDG_CONFIG_HOME", home + "/.config")
saved = os.environ.get("MAGELLAN_PANELS_SAVED", here + "/before.json"); hypr = conf + "/hypr/hyprland.conf"; line = "source = ~/.config/magellan-panels/panels.conf"
def msg(*a):
    r = subprocess.run(["noctalia", "msg", *a], capture_output=True, text=True); t = r.stdout.strip()
    return None if r.returncode or t.startswith("error") or r.stderr.startswith("error") else t
def put(k, v):
    if msg("config-set", k, v) is None: print("  Noctalia did not accept", k, "=", v); return False
    return True
look = [l.rstrip("\n").replace("@HOME@", home).split("\t") for l in open(here + "/look.tsv") if l.strip()]
def on():
    if msg("color-scheme-get") is None: sys.exit("Noctalia is not answering. Nothing changed.")
    if not os.path.exists(saved):
        old = {k: msg("config-get", k) for k, _ in look}
        for k in old:                                         # not set before: these are Noctalia's own defaults
            if old[k] is None: old[k] = "false" if k.endswith("colorize") else "''"
        json.dump({"scheme": msg("color-scheme-get"), "look": old}, open(saved + ".new", "w"), indent=1); os.replace(saved + ".new", saved)
        state = os.environ.get("XDG_STATE_HOME", home + "/.local/state") + "/noctalia/settings.toml"; shutil.copy2(state, state + ".backup-panels-" + time.strftime("%Y%m%d-%H%M%S"))
    os.makedirs(conf + "/noctalia/palettes", exist_ok=True); shutil.copyfile(here + "/Magellan.json", conf + "/noctalia/palettes/Magellan.json")
    if msg("color-scheme-set", "custom", "Magellan") is None: sys.exit("Noctalia did not accept the colours.")
    ok = all([put(k, v) for k, v in look])
    if os.path.exists(hypr) and line not in open(hypr).read().split("\n"):
        shutil.copy2(hypr, hypr + ".backup-panels-" + time.strftime("%Y%m%d-%H%M%S")); open(hypr, "a").write("# Magellan panels\n" + line + "\n")
    subprocess.run(["hyprctl", "reload"], stdout=subprocess.DEVNULL); print("The violet bar and popups are on." if ok else "On, with the exceptions above.", "Undo: ~/.config/magellan-panels/off.sh")
def off():
    if not os.path.exists(saved): sys.exit("The violet look is not on.")
    old = json.load(open(saved)); ok = all([put(k, v) for k, v in old["look"].items()]); s = old["scheme"].split(None, 1)
    ok = msg("color-scheme-set", *s) is not None and ok
    if os.path.exists(hypr): t = open(hypr).read(); open(hypr, "w").write(t.replace("# Magellan panels\n" + line + "\n", ""))
    subprocess.run(["hyprctl", "reload"], stdout=subprocess.DEVNULL)
    if ok: os.rename(saved, saved + ".used"); print("Your old bar and popups are back.")
    else: print("Some values were not accepted. Your old settings file is kept as ~/.local/state/noctalia/settings.toml.backup-panels-*")
if __name__ == "__main__": on() if sys.argv[1:] == ["on"] else off()

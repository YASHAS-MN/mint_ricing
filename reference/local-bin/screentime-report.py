#!/usr/bin/env python3

import json
import shutil
import subprocess
import sys
from pathlib import Path
from datetime import datetime, timedelta
from collections import defaultdict

# ── Configuration ──────────────────────────────

SOURCE = Path.home() / ".local/state/noctalia/screen_time.json"

GOLD = (255, 212, 121)
PURPLE = (198, 120, 255)
LAVENDER = (216, 180, 254)
CYAN = (125, 232, 255)
WHITE = (250, 247, 255)
MUTED = (220, 205, 239)
DIM = (125, 104, 151)

RESET = "\033[0m"

def paint(text, rgb, bold=True):
    if not sys.stdout.isatty():
        return str(text)
    r, g, b = rgb
    weight = "1;" if bold else ""
    return f"\033[{weight}38;2;{r};{g};{b}m{text}{RESET}"

def fmt(seconds):
    seconds = int(seconds)
    h, rem = divmod(seconds, 3600)
    m, s = divmod(rem, 60)
    if h:
        return f"{h}h {m}m"
    if m:
        return f"{m}m {s}s"
    return f"{s}s"

# ── Report period ──────────────────────────────

try:
    days = int(sys.argv[1]) if len(sys.argv) > 1 else 1
    if not 1 <= days <= 365:
        raise ValueError
except ValueError:
    sys.exit("Usage: screentime [1-365 days]")

now = datetime.now()
today = now.date()
start_date = today - timedelta(days=days - 1)

try:
    data = json.loads(SOURCE.read_text())
except (OSError, json.JSONDecodeError) as e:
    sys.exit(f"Unable to read Noctalia screen time: {e}")

# ── Friendly application names ─────────────────

names = {
    "google-chrome": "Chrome",
    "brave-browser-nightly": "Brave Nightly",
    "brave-browser": "Brave",
    "com.anthropic.Claude": "Claude",
    "org.gnome.Terminal": "Terminal",
    "org.gnome.Terminal.Preferences": "Terminal Settings",
    "md.obsidian.Obsidian": "Obsidian",
    "dev.zed.Zed": "Zed",
    "gedit": "Text Editor",
    "nemo": "Files",
    "xreader": "Document Viewer",
    "xviewer": "Image Viewer",
    "conky": "Conky",
    "mintinstall": "Software Manager",
    "mintupdate": "Update Manager",
    "blueman-manager": "Bluetooth",
    "org.gnome.Calculator": "Calculator",
    "org.gnome.SimpleScan": "Document Scanner",
    "Sticky.py": "Sticky Notes",
}

def app_name(key):
    if key in names:
        return names[key]
    if key.startswith("brave-") and key.endswith("-Default"):
        return "Brave Web App"
    if key.startswith("chrome-") and key.endswith("-Default"):
        return "Chrome Web App"
    return key

# ── Read Noctalia statistics ────────────────────

apps = defaultdict(int)
hourly = [0] * 24
daily = {}
total = 0
recorded_days = 0

for offset in range(days):
    date = start_date + timedelta(days=offset)
    record = data.get(date.isoformat(), {})

    hours = record.get("hourly", [0] * 24)
    day_total = sum(hours)

    daily[date] = day_total
    total += day_total

    if record:
        recorded_days += 1

    for i, seconds in enumerate(hours[:24]):
        hourly[i] += seconds

    for app, seconds in record.get("apps", {}).items():
        apps[app_name(app)] += seconds

# ── Suspend duration from systemd ───────────────

def suspend_time():
    start = datetime.combine(
        start_date, datetime.min.time()
    ).timestamp()
    end = now.timestamp()

    try:
        output = subprocess.check_output(
            [
                "journalctl",
                "-u", "systemd-suspend.service",
                "--since",
                (start_date - timedelta(days=1)).isoformat(),
                "-o", "short-unix",
                "--no-pager"
            ],
            stderr=subprocess.DEVNULL,
            text=True
        )
    except (OSError, subprocess.CalledProcessError):
        return None

    began = None
    seconds = 0

    for line in output.splitlines():
        try:
            ts = float(line.split()[0])
        except (ValueError, IndexError):
            continue

        if "Starting" in line or "Suspending" in line:
            if began is None:
                began = ts

        elif (
            "Finished" in line or "Deactivated" in line
        ) and began is not None:
            seconds += max(
                0, min(ts, end) - max(began, start)
            )
            began = None

    return int(seconds)

sleep = suspend_time()

# ── Responsive terminal layout ─────────────────

cols = shutil.get_terminal_size((80, 24)).columns
width = min(62, cols - 5)

if width < 30:
    print(f"Screen time: {fmt(total)}")
    print(f"Suspend: {fmt(sleep) if sleep is not None else 'N/A'}")
    for app, secs in sorted(apps.items(), key=lambda x: -x[1]):
        print(f"{app}: {fmt(secs)}")
    sys.exit(0)

rows = []

def add(text=""):
    rows.append(text)

def bar(pct, length, colour=PURPLE):
    filled = max(0, min(length, round(pct * length / 100)))
    return (
        paint("━" * filled, colour)
        + paint("┄" * (length - filled), DIM, False)
    )

# ── Header ─────────────────────────────────────

add(paint("S C R E E N T I M E", GOLD))

if days == 1:
    add(paint(now.strftime("%A / %d %b %Y").upper(), MUTED))
else:
    add(paint(
        f"{start_date:%d %b} - {today:%d %b %Y}".upper(),
        MUTED
    ))

add()

half = width // 2

add(
    paint(f"{'ACTIVE':<{half}}", LAVENDER)
    + paint("SUSPENDED", CYAN)
)

add(
    paint(f"{fmt(total):<{half}}", WHITE)
    + paint(fmt(sleep) if sleep is not None else "N/A", WHITE)
)

if days > 1:
    add(paint(
        f"Recorded days: {recorded_days}/{days}",
        MUTED
    ))

add()

# ── Hourly activity graph ───────────────────────

add(paint("H O U R L Y  A C T I V I T Y", LAVENDER))

if days > 1:
    add(paint("Average across selected days", MUTED))

levels = " ▁▂▃▄▅▆▇█"
cell_width = 2 if width >= 48 else 1
graph_width = 24 * cell_width

for threshold in (16, 8, 0):
    line = ""

    for hour, seconds in enumerate(hourly):
        scaled = min(24, round(seconds / (3600 * days) * 24))
        level = max(0, min(8, scaled - threshold))

        if level:
            colour = (
                (198, 168, 233) if hour % 3 == 0
                else PURPLE
            )
            line += paint(
                levels[level] * cell_width, colour
            )
        else:
            line += paint(
                "·" * cell_width if threshold == 0
                else " " * cell_width,
                DIM, False
            )

    add(line)

labels = [" "] * graph_width

for hour, label in [(0, "00"), (6, "06"), (12, "12"), (18, "18")]:
    pos = hour * cell_width
    labels[pos:pos+2] = list(label)

labels[-2:] = list("24")
add(paint("".join(labels), MUTED))

add()

# ── Per-application usage ────────────────────────

add(paint("A P P L I C A T I O N S", LAVENDER))
add()

if not apps:
    add(paint("No activity recorded.", MUTED))
else:
    ranked = sorted(
        apps.items(), key=lambda x: -x[1]
    )

    # Keep the default report compact.
    visible = ranked[:8]
    remaining = sum(secs for _, secs in ranked[8:])

    if remaining:
        visible.append(("Other apps", remaining))

    for app, secs in visible:
        pct = secs / total * 100 if total else 0

        if width >= 46:
            name_width = 16
            duration_width = 11
            bar_width = width - name_width - duration_width - 9

            name = (
                app if len(app) <= name_width
                else app[:name_width-1] + "…"
            )

            add(
                paint(f"{name:<{name_width}}", WHITE)
                + " "
                + bar(pct, bar_width)
                + " "
                + paint(f"{fmt(secs):>{duration_width}}", WHITE)
                + " "
                + paint(f"{pct:5.1f}%", LAVENDER)
            )

        else:
            name_width = width - 19
            name = (
                app if len(app) <= name_width
                else app[:name_width-1] + "…"
            )

            add(
                paint(f"{name:<{name_width}}", WHITE)
                + " "
                + paint(f"{fmt(secs):>11}", WHITE)
                + " "
                + paint(f"{pct:5.1f}%", LAVENDER)
            )
            add(bar(pct, width))

add()
add(paint("MAGELLAN / NOCTALIA", MUTED))

# ── Premium amethyst border ─────────────────────

stops = [
    (0.00, (98, 65, 132)),
    (0.25, (148, 112, 185)),
    (0.48, (198, 168, 233)),
    (0.72, (150, 116, 182)),
    (1.00, (73, 51, 79))
]

def gradient(t):
    t = max(0, min(1, t))
    for (a, c1), (b, c2) in zip(stops, stops[1:]):
        if a <= t <= b:
            f = (t-a)/(b-a)
            return tuple(
                round(x + (y-x)*f)
                for x, y in zip(c1, c2)
            )
    return stops[-1][1]

print()

print(
    paint("╭", gradient(0.10), False)
    + "".join(
        paint("─", gradient(0.10 + 0.90*i/10), False)
        for i in range(11)
    )
)

for i, row in enumerate(rows):
    t = 0.10 + 0.65*i/max(len(rows)-1, 1)
    print(paint("│", gradient(t), False) + "  " + row)

print(
    paint("╰", gradient(0.75), False)
    + "".join(
        paint("─", gradient(0.75 + 0.25*i/(width+1)), False)
        for i in range(width+2)
    )
)

print()

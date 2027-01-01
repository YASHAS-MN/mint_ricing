import gi
import os
import math
import glob
import time
import shutil
import cairo
from datetime import datetime

gi.require_version("Gtk", "3.0")
gi.require_version("GtkLayerShell", "0.1")
from gi.repository import Gtk, GtkLayerShell, GLib, Gdk, GdkPixbuf

WIDTH, HEIGHT = 338, 630

original = GdkPixbuf.Pixbuf.new_from_file(
    os.path.expanduser("~/.conky/victorConky/LinuxLarge.png")
)
tux = original.new_subpixbuf(145, 245, 65, 59).copy()


def read(path, default=""):
    try:
        with open(path) as f:
            return f.read().strip()
    except OSError:
        return default

def number(path):
    try:
        return float(read(path))
    except ValueError:
        return None

def sensor(name):
    for path in glob.glob("/sys/class/hwmon/hwmon*"):
        if read(path + "/name") == name:
            return path
    return None

cpu_sensor = sensor("k10temp")
gpu_sensor = sensor("amdgpu")
ssd_sensor = sensor("nvme")
battery = "/sys/class/power_supply/BAT0"

def temperature(path):
    if path:
        value = number(path + "/temp1_input")
        if value is not None:
            return f"{value / 1000:.0f}°C"
    return "N/A"

def cpu_times():
    v = list(map(int, read("/proc/stat").splitlines()[0].split()[1:]))
    return sum(v[:8]), v[3] + v[4]

def disk_times():
    for line in read("/proc/diskstats").splitlines():
        v = line.split()
        if v[2] == "nvme0n1":
            return int(v[5]), int(v[9])
    return 0, 0

previous_cpu = cpu_times()
previous_disk = disk_times()
previous_time = time.monotonic()
stats = {}

window = Gtk.Window()
window.set_decorated(False)
window.set_app_paintable(True)
window.set_default_size(WIDTH, HEIGHT)

GtkLayerShell.init_for_window(window)
GtkLayerShell.set_namespace(window, "magellan-monitor")
GtkLayerShell.set_layer(window, GtkLayerShell.Layer.BOTTOM)
GtkLayerShell.set_anchor(window, GtkLayerShell.Edge.RIGHT, True)
GtkLayerShell.set_anchor(window, GtkLayerShell.Edge.TOP, True)
GtkLayerShell.set_margin(window, GtkLayerShell.Edge.RIGHT, 20)
GtkLayerShell.set_margin(window, GtkLayerShell.Edge.TOP, 200)
GtkLayerShell.set_exclusive_zone(window, 0)
GtkLayerShell.set_keyboard_mode(window, GtkLayerShell.KeyboardMode.NONE)

visual = window.get_screen().get_rgba_visual()
if visual:
    window.set_visual(visual)

area = Gtk.DrawingArea()
area.set_size_request(WIDTH, HEIGHT)
window.add(area)

def update():
    global previous_cpu, previous_disk, previous_time

    current = cpu_times()
    total = current[0] - previous_cpu[0]
    idle = current[1] - previous_cpu[1]
    cpu = 100 * (1 - idle / total) if total else 0
    previous_cpu = current

    mem = {
        l.split(":")[0]: int(l.split()[1])
        for l in read("/proc/meminfo").splitlines()
    }

    ram_total = mem["MemTotal"]
    ram_used = ram_total - mem["MemAvailable"]
    swap_total = mem.get("SwapTotal", 0)
    swap_free = mem.get("SwapFree", 0)
    swap = 100 * (swap_total - swap_free) / swap_total if swap_total else 0

    disk = shutil.disk_usage("/")
    disk_pct = disk.used / disk.total * 100

    now = time.monotonic()
    current_disk = disk_times()
    elapsed = max(now - previous_time, 0.001)
    activity = sum(max(0, a-b) for a,b in zip(
        current_disk, previous_disk
    )) * 512 / elapsed / 1048576
    previous_disk = current_disk
    previous_time = now

    gpu = None
    if gpu_sensor:
        gpu = number(gpu_sensor + "/device/gpu_busy_percent")

    charge = number(battery + "/capacity")
    power = number(battery + "/power_now")

    if power is None:
        current_bat = number(battery + "/current_now")
        voltage = number(battery + "/voltage_now")
        if current_bat is not None and voltage is not None:
            power = current_bat * voltage / 1000000

    uptime = int(float(read("/proc/uptime", "0").split()[0]))

    stats.update(
        cpu=f"{cpu:.0f}%",
        cpu_temp=temperature(cpu_sensor),
        ram=f"{ram_used / 1048576:.1f} GB",
        ram_pct=f"{ram_used / ram_total * 100:.0f}%",
        gpu=f"{gpu:.0f}%" if gpu is not None else "N/A",
        gpu_temp=temperature(gpu_sensor),
        disk=f"{disk_pct:.0f}%",
        disk_space=f"{disk.used / 2**30:.0f}/{disk.total / 2**30:.0f} GiB",
        disk_temp=temperature(ssd_sensor),
        disk_io=f"{activity:.1f} MB/s",
        swap=f"{swap:.0f}%",
        battery=f"{charge:.0f}%" if charge is not None else "N/A",
        power=f"{abs(power) / 1000000:.1f} W" if power is not None else "N/A",
        uptime=f"{uptime // 3600}h {(uptime % 3600) // 60}m"
    )

    area.queue_draw()
    return True

def text(cr, x, y, value, size=14, color=(1,1,1), font="Zekton"):
    cr.select_font_face(font, cairo.FONT_SLANT_NORMAL,
                        cairo.FONT_WEIGHT_BOLD)
    cr.set_font_size(size)
    ext = cr.text_extents(value)
    cr.move_to(x - ext.width / 2 - ext.x_bearing, y)
    cr.text_path(value)
    cr.set_source_rgb(*color)
    cr.fill()

def hexagon(cr, x, y, radius, label, value, sub, accent):
    for i in range(6):
        a = math.radians(i * 60 - 30)
        px = x + radius * math.cos(a)
        py = y + radius * math.sin(a)
        if i == 0:
            cr.move_to(px, py)
        else:
            cr.line_to(px, py)

    cr.close_path()
    cr.set_source_rgba(0.035, 0.05, 0.085, 0.50)
    cr.fill_preserve()
    cr.set_source_rgba(*accent, 0.9)
    cr.set_line_width(1.3)
    cr.stroke()

    text(cr, x, y-21, label, 12, accent)
    text(cr, x, y+4, value, 24)
    text(cr, x, y+24, sub, 11, (0.8,0.84,0.9))

def draw(widget, cr):
    cr.set_operator(cairo.OPERATOR_SOURCE)
    cr.set_source_rgba(0,0,0,0)
    cr.paint()
    cr.set_operator(cairo.OPERATOR_OVER)

    blue = (0.55,0.79,1)
    purple = (0.77,0.70,1)
    amber = (1,0.73,0.42)
    green = (0.53,0.88,0.73)

    hexagon(cr, 276, 174, 62, "", "", "", blue)

    cr.save()
    cr.translate(98, -94)

    outline = [
        (167,233), (177,232), (188,234),
        (192,241), (192,254), (198,262),
        (206,278), (205,285), (211,292),
        (209,297), (195,303), (185,303),
        (180,299), (166,303), (158,303),
        (147,299), (147,286), (154,282),
        (158,272), (164,260), (168,253)
    ]

    cr.move_to(*outline[0])
    for point in outline[1:]:
        cr.line_to(*point)
    cr.close_path()
    cr.clip()

    Gdk.cairo_set_source_pixbuf(cr, original, 0, 0)
    cr.paint()
    cr.restore()

    now = datetime.now()

    text(cr, 169, 25, os.getenv("USER", "magellan").upper(), 14, blue)
    text(cr, 169, 76, now.strftime("%H:%M"), 48, amber)
    text(cr, 169, 100, now.strftime("%d %B %Y"), 15, font="Chinacat")

    hexagon(cr, 169, 174, 62, "CPU",
            stats["cpu"], stats["cpu_temp"], blue)

    hexagon(cr, 115, 270, 62, "RAM",
            stats["ram"], stats["ram_pct"] + " used", purple)

    hexagon(cr, 223, 270, 62, "AMD GPU",
            stats["gpu"], stats["gpu_temp"], green)

    hexagon(cr, 169, 366, 62, "STORAGE",
            "", "", amber)
    storage = shutil.disk_usage("/")
    text(cr, 169, 370,
         f"{storage.used / 10**9:.0f}/{storage.total / 10**9:.0f}", 20)
    text(cr, 169, 386, "GB", 11)
    text(cr, 169, 404, stats["disk_temp"], 12)

    hexagon(cr, 115, 462, 62, "BATTERY",
            stats["battery"], stats["power"], green)

    hexagon(cr, 223, 462, 62, "SWAP",
            stats["swap"], "Memory", purple)

    text(cr, 169, 554, "Disk I/O  " + stats["disk_io"], 13)
    text(cr, 169, 576, "Uptime  " + stats["uptime"], 13)
    text(cr, 169, 598, os.uname().release, 12, blue)
    text(cr, 169, 618, "LINUX  /  " + os.uname().machine, 11)

    return False

def click_through(widget):
    widget.get_window().input_shape_combine_region(
        cairo.Region(), 0, 0
    )

area.connect("draw", draw)
window.connect("realize", click_through)
window.connect("destroy", Gtk.main_quit)

update()
GLib.timeout_add_seconds(2, update)
window.show_all()
Gtk.main()

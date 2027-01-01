#!/usr/bin/env python3
"""Local A/B trial. No changes to Hyprland, autostart, or the original widget."""
import argparse
import json
import os
from pathlib import Path
import re
import signal
import statistics
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parent
ORIGINAL = Path.home() / ".config/desktop-widget/widget.py"
NATIVE = ROOT / "magellan-monitor"


def cmdline(pid):
    return (Path("/proc") / str(pid) / "cmdline").read_bytes().decode(
        errors="surrogateescape").strip("\0").split("\0")


def processes():
    found = {"python": [], "native": [], "hyprland": [], "noctalia": []}
    for proc in Path("/proc").iterdir():
        if not proc.name.isdigit():
            continue
        try:
            pid = int(proc.name)
            args = cmdline(pid)
            exe = Path(os.readlink(proc / "exe").removesuffix(" (deleted)"))
            if exe == NATIVE:
                # Exclude standalone preview processes.
                if "--render" not in args:
                    found["native"].append(pid)
            elif exe.name.startswith("python3") and len(args) > 1:
                script = Path(args[1])
                if not script.is_absolute():
                    script = Path(os.readlink(proc / "cwd")) / script
                if script.resolve() == ORIGINAL.resolve():
                    found["python"].append(pid)
            elif exe.name == "Hyprland" and "--watchdog-fd" in args:
                found["hyprland"].append(pid)
            elif exe.name == "noctalia":
                found["noctalia"].append(pid)
        except (OSError, ValueError):
            continue
    return found


def layer_visible(pid):
    try:
        output = subprocess.check_output(["hyprctl", "layers"], text=True,
                                         stderr=subprocess.DEVNULL, timeout=2)
    except (OSError, subprocess.SubprocessError):
        return False
    return any("namespace: magellan-monitor" in line
               and re.search(rf"\bpid:\s*{pid}\b", line)
               for line in output.splitlines())


def launch(command, name):
    log = ROOT / f"{name}.log"
    with log.open("w") as out:
        child = subprocess.Popen(command, cwd=ROOT, stdin=subprocess.DEVNULL,
                                 stdout=out, stderr=subprocess.STDOUT,
                                 start_new_session=True,
                                 env={**os.environ, "GDK_BACKEND": "wayland"})
    deadline = time.monotonic() + 12
    try:
        while time.monotonic() < deadline:
            if child.poll() is not None:
                raise RuntimeError(f"{name} exited ({child.returncode}); see {log}")
            if layer_visible(child.pid):
                # Native startup must also have drawn a frame.
                if name != "native" or "READY" in log.read_text(errors="replace"):
                    return child.pid
            time.sleep(.25)
        raise RuntimeError(f"{name} did not create the expected layer; see {log}")
    except BaseException:
        if child.poll() is None:
            child.terminate()
            try:
                child.wait(timeout=5)
            except subprocess.TimeoutExpired:
                print(f"Warning: PID {child.pid} did not stop; inspect it.", file=sys.stderr)
        raise


def stop(kind, pid):
    # Do not signal unrelated/reused PIDs.
    if pid not in processes()[kind]:
        return
    try:
        os.kill(pid, signal.SIGTERM)
    except ProcessLookupError:
        return
    deadline = time.monotonic() + 6
    while time.monotonic() < deadline:
        if pid not in processes()[kind]:
            return
        time.sleep(.15)
    raise RuntimeError(f"{kind} PID {pid} did not terminate; no SIGKILL sent.")


def start():
    current = processes()
    if current["native"]:
        raise RuntimeError("Native monitor already running. Use status or restore.")
    if len(current["python"]) != 1:
        raise RuntimeError("Expected exactly one running original Python widget; no changes made.")
    if not NATIVE.is_file():
        raise RuntimeError("Run ./build.sh first.")
    pid = launch([str(NATIVE)], "native")
    try:
        stop("python", current["python"][0])
    except BaseException:
        stop("native", pid)
        raise
    print(f"Trial running (native PID {pid}); original files and autostart untouched.")
    print("Restore at any time: python3 trial.py restore")


def restore():
    current = processes()
    if not ORIGINAL.is_file():
        raise RuntimeError("Original widget file missing; native monitor left running.")
    if len(current["python"]) > 1:
        raise RuntimeError("Multiple original widgets found; inspect with status.")
    if not current["python"]:
        pid = launch(["/usr/bin/python3", str(ORIGINAL)], "python")
        print(f"Original widget started (PID {pid}).")
    elif not layer_visible(current["python"][0]):
        raise RuntimeError("Original process exists but layer not visible; native left running.")
    for pid in current["native"]:
        stop("native", pid)
    print("Original Python widget restored; autostart remains unchanged.")


def proc_ticks(pid):
    raw = (Path("/proc") / str(pid) / "stat").read_text()
    fields = raw[raw.rfind(")") + 2:].split()
    return int(fields[11]) + int(fields[12]), int(fields[19])


def pss(pid):
    with (Path("/proc") / str(pid) / "smaps_rollup").open() as f:
        for line in f:
            if line.startswith("Pss:"):
                return int(line.split()[1]) / 1024
    raise RuntimeError(f"Unable to read PSS for {pid}")


def memory_used():
    vals = {}
    for line in Path("/proc/meminfo").read_text().splitlines():
        name, val = line.split(":", 1)
        if name in ("MemTotal", "MemAvailable"):
            vals[name] = int(val.split()[0])
    return (vals["MemTotal"] - vals["MemAvailable"]) / 1024


def benchmark(seconds):
    found = processes()
    if len(found["python"]) + len(found["native"]) != 1:
        raise RuntimeError("Expected exactly one monitor. Run status.")
    variant = "native" if found["native"] else "python"
    groups = {k: found[k] for k in (variant, "hyprland", "noctalia") if found[k]}
    if any(len(pids) != 1 for pids in groups.values()):
        raise RuntimeError(f"Multiple instances in a benchmark group: {groups}")
    pids = {k: v[0] for k,v in groups.items()}
    print(f"Measuring {variant} for {seconds}s. Leave desktop idle; do not change wallpaper or play music.", flush=True)
    tick0 = {k: proc_ticks(p) for k,p in pids.items()}
    begin = time.monotonic()
    series = {k: [] for k in pids}
    system = []
    deadline = begin + seconds
    while True:
        for k,p in pids.items():
            if proc_ticks(p)[1] != tick0[k][1]:
                raise RuntimeError("Process restarted during measurement.")
            series[k].append(pss(p))
        system.append(memory_used())
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            break
        time.sleep(min(5,remaining))
    end = time.monotonic()
    hz = os.sysconf("SC_CLK_TCK")
    ncpu = os.cpu_count() or 1
    result = {"variant": variant, "seconds": round(end-begin,2), "logical_cpus": ncpu,
              "system_memory_used_mean_mib": round(statistics.mean(system),2), "processes": {}}
    print(f"{'Component':<16} {'PSS mean MiB':>14} {'PSS peak MiB':>14} {'CPU/core %':>12} {'CPU/all %':>11}")
    for k,p in pids.items():
        ticks,starttime = proc_ticks(p)
        if starttime != tick0[k][1]:
            raise RuntimeError("Process restarted during measurement.")
        cpu = (ticks-tick0[k][0])/hz/(end-begin)*100
        item = {"pid":p,"pss_mean_mib":round(statistics.mean(series[k]),2),
                "pss_peak_mib":round(max(series[k]),2),"cpu_one_core_percent":round(cpu,3),
                "cpu_all_cores_percent":round(cpu/ncpu,4)}
        result["processes"][k] = item
        print(f"{k:<16} {item['pss_mean_mib']:>14.2f} {item['pss_peak_mib']:>14.2f} {cpu:>12.3f} {cpu/ncpu:>11.4f}")
    path = ROOT / f"benchmark-{variant}-{time.strftime('%Y%m%d-%H%M%S')}.json"
    path.write_text(json.dumps(result,indent=2)+"\n")
    print(f"System RAM used (mean): {result['system_memory_used_mean_mib']:.2f} MiB")
    print(f"Saved {path.name}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action",choices=("status","start","restore","benchmark"))
    parser.add_argument("--seconds",type=int,default=60)
    args = parser.parse_args()
    if args.action == "status":
        print(json.dumps(processes(),indent=2))
    elif args.action == "start":
        start()
    elif args.action == "restore":
        restore()
    else:
        if not 10 <= args.seconds <= 600:
            parser.error("--seconds must be between 10 and 600")
        benchmark(args.seconds)

if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, ValueError) as exc:
        sys.exit(f"Trial: {exc}")

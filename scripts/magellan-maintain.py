#!/usr/bin/env python3
"""Read-only drift report, explicit source sync, and private local snapshot."""
import argparse
import hashlib
import io
import os
from pathlib import Path
import subprocess
import tarfile
import tempfile
from datetime import datetime

ROOT = Path(__file__).resolve().parents[1]
HOME = Path.home()
CONFIG = HOME / ".config"
PRIVATE = {"config/magellan-dial/dial.conf", "config/fastfetch/magellan.jsonc"}
EXTRA = {"config/desktop-widget/README.md", "config/magellan-atlas/README.md",
         "config/magellan-level/test-power.c", "config/magellan-atlas/sample.json"}
COMPONENTS = ("magellan-atlas", "magellan-dial", "magellan-drop", "magellan-level",
              "magellan-lock", "magellan-login", "magellan-logo", "magellan-panels",
              "magellan-slices", "magellan-windows", "desktop-widget", "fastfetch", "btop")

def git(*args):
    return subprocess.check_output(["git", "-C", str(ROOT), *args])

def regular(p):
    return p.is_file() and not p.is_symlink()

def mappings():
    for name in sorted(set(git("ls-files", "-z").decode().split("\0"))):
        if not name or name in EXTRA or name.endswith("/README.md"):
            continue
        if name == "config/hypr-magellan.conf":
            yield name, CONFIG / "hypr/magellan.conf", False, True
        elif name.startswith("config/") and name.split("/")[1] in COMPONENTS:
            rel = name.removeprefix("config/")
            live = CONFIG / rel
            if rel.startswith("desktop-widget/") and not regular(live):
                fallback = HOME / "Downloads/magellan-monitor-native" / Path(rel).name
                if regular(fallback):
                    live = fallback
            yield name, live, name not in PRIVATE, False
        elif name.startswith("reference/hypr/"):
            yield name, CONFIG / "hypr" / Path(name).name, False, False
        elif name.startswith("reference/local-bin/"):
            yield name, HOME / ".local/bin" / Path(name).name, False, False
        elif name.startswith("reference/applications/"):
            yield name, HOME / ".local/share/applications" / Path(name).name, False, False
        elif name == "reference/legacy/widget.py":
            yield name, CONFIG / "desktop-widget/widget.py", False, True
        elif name.startswith("boot/magellan/theme/"):
            yield name, Path("/usr/share/plymouth/themes/magellan") / Path(name).name, False, True

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def state(name, live, editable, optional):
    if not regular(live):
        return "OPTIONAL" if optional else "MISSING"
    repo = ROOT / name
    if not regular(repo):
        return "REPO-MISSING"
    if digest(repo) == digest(live):
        return "MATCH"
    return "DRIFT" if editable else "REVIEW"

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["status", "sync", "backup"])
    parser.add_argument("--apply", action="store_true", help="copy selected DRIFT files to repo")
    parser.add_argument("--file", action="append", default=[], help="tracked relative path; repeat for each reviewed file")
    args = parser.parse_args()
    if args.action != "sync" and (args.apply or args.file):
        parser.error("--apply/--file are sync options")
    if args.apply and not args.file:
        parser.error("select reviewed paths with --file before --apply")
    rows = list(mappings())
    known = {r[0]: r for r in rows}
    if any(p not in known for p in args.file):
        parser.error("unknown or unmapped repository path")
    if args.action == "backup":
        dest = HOME / ".local/state/magellan/snapshots"
        dest.mkdir(mode=0o700, parents=True, exist_ok=True)
        if dest.is_symlink() or dest.stat().st_uid != os.getuid():
            raise SystemExit("Unsafe snapshot directory")
        fd, filename = tempfile.mkstemp(prefix=datetime.now().strftime("%Y%m%d-%H%M%S-"), suffix=".tar.gz", dir=dest)
        count = 0
        try:
            with os.fdopen(fd, "wb") as output, tarfile.open(fileobj=output, mode="w:gz") as archive:
                for name, live, _, _ in rows:
                    if not regular(live):
                        print("SKIP", live)
                        continue
                    # Archive exact regular content, never follow a final symlink.
                    data = live.read_bytes()
                    info = tarfile.TarInfo("live/" + str(live).lstrip("/"))
                    info.size = len(data); info.mode = 0o600 | (live.stat().st_mode & 0o100)
                    archive.addfile(info, io.BytesIO(data)); count += 1
            print(f"Private snapshot ({count} files, mode 0600): {filename}")
            print("Contains local settings: do not upload. No boot image, caches, logs or full home backup.")
        except BaseException:
            Path(filename).unlink(missing_ok=True)
            raise
        return
    selected = [r for r in rows if not args.file or r[0] in args.file]
    changes = []
    for name, live, editable, optional in selected:
        result = state(name, live, editable, optional)
        print(f"{result:12} {name} <- {live}")
        if result == "DRIFT":
            changes.append((name, live))
        elif args.apply and result != "MATCH":
            raise SystemExit("Not eligible for automatic sync; review manually.")
    if args.action == "status":
        print("\nNew component directories (review and add source explicitly):")
        for d in sorted(CONFIG.glob("magellan-*")):
            if d.is_dir() and d.name not in COMPONENTS:
                print("UNMAPPED", d)
        print("REVIEW = local/template/reference difference, not automatically copied.")
    elif args.apply:
        for name, _ in changes:
            if git("status", "--porcelain", "--", name):
                raise SystemExit(f"Refusing to overwrite uncommitted repository changes: {name}")
        for name, live in changes:
            (ROOT / name).write_bytes(live.read_bytes())
        print(f"Copied {len(changes)} selected files. Review git diff; no commit or push made.")
    else:
        print("Dry run. Select individual DRIFT files with --file PATH --apply after inspecting them.")

if __name__ == "__main__":
    main()

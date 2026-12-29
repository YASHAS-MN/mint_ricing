#!/usr/bin/env python3
"""Prepares small images, dominant colors and the text atlas for the slices picker.

Only new or changed files are processed. Exit code: 0 nothing changed, 10 index updated.
"""
import colorsys, hashlib, os, re, subprocess, sys, tomllib
from concurrent.futures import ThreadPoolExecutor
from PIL import Image, ImageDraw, ImageFont, ImageOps

Image.MAX_IMAGE_PIXELS = 400_000_000
W, H = 776, 436
CACHE = os.path.expanduser("~/.cache/magellan-slices")
INDEX = os.path.join(CACHE, "index")
# upper hue limit in degrees -> bucket (1 red .. 7 pink, 8 gray)
HUES = ((15, 1), (42, 2), (68, 3), (165, 4), (255, 5), (290, 6), (345, 7), (361, 1))


def folder():
    try:
        with open(os.path.expanduser("~/.local/state/noctalia/settings.toml"), "rb") as f:
            return os.path.expanduser(tomllib.load(f)["wallpaper"]["directory"])
    except (OSError, KeyError, ValueError):
        return os.path.expanduser("~/Pictures")


def is_image(path):
    try:
        with open(path, "rb") as f:
            h = f.read(12)
    except OSError:
        return False
    return h[:3] == b"\xff\xd8\xff" or h[:4] == b"\x89PNG" or (h[:4] == b"RIFF" and h[8:] == b"WEBP")


def order(path):
    """Folder first, then number: op2 comes before op10."""
    return [(0, int(t), "") if t.isdecimal() else (1, 0, t) for t in re.split(r"(\d+)", path.lower()) if t]


def find(top):
    out = []
    for root, dirs, names in os.walk(top):
        dirs[:] = [d for d in dirs if not d.startswith(".")]
        out += [os.path.join(root, n) for n in names if n.lower().endswith((".jpg", ".jpeg", ".png", ".webp"))]
    return sorted((p for p in out if not set("\n\t") & set(p) and is_image(p)), key=order)


def color(im):
    """Bucket of the most noticeable hue, and the average color as rrggbb."""
    small = im.resize((40, 24), Image.Resampling.BOX)
    raw = small.tobytes()
    px = [raw[i:i + 3] for i in range(0, len(raw), 3)]
    avg = "%02x%02x%02x" % tuple(sum(p[c] for p in px) // len(px) for c in range(3))
    score, vivid = {}, 0.0
    for p in px:
        h, s, v = colorsys.rgb_to_hsv(*(c / 255 for c in p))
        weight = s * v
        if s > 0.18 and v > 0.12:
            vivid += weight
            b = next(b for top, b in HUES if h * 360 < top)
            score[b] = score.get(b, 0) + weight
    if vivid / len(px) < 0.05:
        return 8, avg
    return max(score, key=score.get), avg


def prepare(path):
    st = os.stat(path)
    key = hashlib.sha1(f"{path}|{st.st_mtime_ns}|{st.st_size}|{W}x{H}".encode("utf-8", "surrogateescape")).hexdigest()
    return key


def build(path, key):
    with Image.open(path) as im:
        im.draft("RGB", (W * 2, H * 2))
        im = ImageOps.exif_transpose(im)
        if im.mode in ("RGBA", "LA", "PA") or "transparency" in im.info:
            im = im.convert("RGBA")
            im = Image.alpha_composite(Image.new("RGBA", im.size, (0, 0, 0, 255)), im)
        im = ImageOps.fit(im.convert("RGB"), (W, H), Image.Resampling.LANCZOS)
    tmp = os.path.join(CACHE, f"{key}.{os.getpid()}.tmp")
    im.save(tmp, "JPEG", quality=93, subsampling=0)
    os.replace(tmp, os.path.join(CACHE, key + ".jpg"))
    return color(im)


def atlas():
    out = os.path.join(CACHE, "atlas")
    if os.path.exists(out):
        return
    font = subprocess.run(["fc-match", "-f", "%{file}", "Valley Sans"], capture_output=True, text=True).stdout
    f = ImageFont.truetype(font, 17)
    try:
        f.set_variation_by_axes([500])
    except OSError:
        pass
    img, x, y, rows = Image.new("L", (512, 128)), 1, 1, []
    d, asc = ImageDraw.Draw(img), f.getmetrics()[0]
    for code in range(32, 127):
        c = chr(code)
        l, t, r, b = f.getbbox(c)
        w, h = r - l, b - t
        if x + w + 1 >= 512:
            x, y = 1, y + 25
        d.text((x - l, y - t), c, font=f, fill=255)
        rows.append((code, x, y, w, h, l, t - asc, f.getlength(c)))
        x += w + 2
    for code in (1, 2):             # icons, drawn large and scaled down: all, search
        ic = Image.new("L", (176, 176))
        q = ImageDraw.Draw(ic)
        if code == 1:
            for a in (16, 96):
                for b in (16, 96):
                    q.rounded_rectangle((a, b, a + 60, b + 60), 14, fill=255)
        else:
            q.ellipse((18, 18, 118, 118), outline=255, width=17)
            q.line((106, 106, 152, 152), fill=255, width=19)
            q.ellipse((143, 143, 161, 161), fill=255)
        if x + 24 >= 512:
            x, y = 1, y + 25
        img.paste(ic.resize((22, 22), Image.Resampling.LANCZOS), (x, y))
        rows.append((code, x, y, 22, 22, 0, 0, 22))
        x += 24
    with open(out + ".tmp", "wb") as o:
        o.write(b"512 128 %d\n" % len(rows))
        for r in rows:
            o.write(b"%d %d %d %d %d %d %d %.3f\n" % r)
        o.write(img.tobytes())
    os.replace(out + ".tmp", out)


def main():
    top = sys.argv[1] if len(sys.argv) > 1 else folder()
    os.makedirs(CACHE, exist_ok=True)
    atlas()
    try:
        with open(INDEX, "rb") as f:
            before = f.read()
    except OSError:
        before = b""
    known = {}
    for line in before.split(b"\n"):
        if line.count(b"\t") == 3:
            b, avg, key, _ = line.split(b"\t")
            known[key.decode()] = (int(b), avg.decode())

    def one(path):
        try:
            key = prepare(path)
            if key in known and os.path.exists(os.path.join(CACHE, key + ".jpg")):
                b, avg = known[key]
            else:
                b, avg = build(path, key)
            return f"{b}\t{avg}\t{key}\t".encode() + os.fsencode(path) + b"\n"
        except Exception:
            return b""
    with ThreadPoolExecutor(4) as pool:
        lines = list(pool.map(one, find(top)))
    after = b"".join(lines)
    if after == before:
        return 0
    with open(INDEX + ".tmp", "wb") as f:
        f.write(after)
    os.replace(INDEX + ".tmp", INDEX)
    keep = {l.split(b"\t")[2].decode() + ".jpg" for l in lines if l}
    for n in os.listdir(CACHE):     # drop previews of files that are gone
        if n.endswith(".jpg") and n not in keep:
            os.unlink(os.path.join(CACHE, n))
    return 10


if __name__ == "__main__":
    sys.exit(main())

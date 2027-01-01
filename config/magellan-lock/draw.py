#!/usr/bin/env python3
"""Draws the lock screen compass layers with the same shapes and colours as the home-screen dial (1.25x)."""
import math, os, numpy as np
from PIL import Image
K, S = 1.25, 1.25 * 420
N = int(S); C = N / 2; R = 186 * K
PURPLE, CYAN, AMBER, WHITE, GLASS, BLACK = (.77,.70,1), (.55,.79,1), (1,.73,.42), (1,1,1), (.035,.05,.085), (0,0,0)
here = os.path.dirname(os.path.abspath(__file__)); out = here + "/plugins/compass/img/"
Y, X = np.mgrid[0:N, 0:N] + .5
cl = lambda v, a=0., b=1.: np.clip(v, a, b)
class Layer:
    def __init__(s): s.p = np.zeros((N, N, 4))
    def over(s, c, a): s.p *= (1 - a)[..., None]; s.p += np.dstack([a * c[0], a * c[1], a * c[2], a])
    def spoke(s, deg, r0, r1, w0, w1, c, al):
        t = math.radians(deg); dx, dy = math.sin(t), -math.cos(t); px, py = X - C - dx * r0 * K, Y - C - dy * r0 * K; L = (r1 - r0) * K
        q = px * dx + py * dy; d = abs(px * dy - py * dx); w = (w0 + (w1 - w0) * cl(q / L)) * K / 2
        s.over(c, cl(.5 - np.maximum(d - w, np.maximum(-q, q - L))) * np.minimum(1, 2 * w + .25) * al)
    def arc(s, r, w, a0, a1, c, al):
        px, py = X - C, Y - C; d = abs(np.hypot(px, py) - r * K) - w * K / 2; t = np.degrees(np.arctan2(px, -py))
        off = (t - (a0 + a1) / 2 + 180) % 360 - 180; e = np.radians(abs(off) - (a1 - a0) / 2) * r * K; s.over(c, cl(.5 - d) * cl(.5 - e) * al)
    def hexagon(s, r, c, glass):
        px, py = abs(X - C), abs(Y - C); r *= K; d = np.maximum(px, px * .5 + py * .8660254) - r * .8660254
        s.over(GLASS, cl(.5 - d) * glass); s.over(BLACK, cl(3 - abs(d)) * .9); s.over(c, cl(1.4 - abs(d)) * .9)
    def save(s, name):
        a = s.p[..., 3:]; rgb = np.divide(s.p[..., :3], a, out=np.zeros((N, N, 3)), where=a > 0)
        Image.fromarray((cl(np.dstack([rgb, a[..., 0]])) * 255 + .5).astype("uint8"), "RGBA").save(out + name, optimize=True)
def conf():
    v = {"latitude": 25.15, "longitude": 82.5}
    try:
        for l in open(os.path.expanduser("~/.config/magellan-dial/dial.conf")):
            k, _, x = l.partition("=")
            if k.strip() in v: v[k.strip()] = float(x)
    except OSError: pass
    return v["latitude"], v["longitude"]
def sun(yday, lat, lon, off=5.5):
    g = 2 * math.pi / 365 * (yday + .5); c, s = math.cos, math.sin
    eq = 229.18 * (.000075 + .001868*c(g) - .032077*s(g) - .014615*c(2*g) - .040849*s(2*g))
    de = .006918 - .399912*c(g) + .070257*s(g) - .006758*c(2*g) + .000907*s(2*g) - .002697*c(3*g) + .00148*s(3*g); la = math.radians(lat)
    h = math.degrees(math.acos(math.cos(math.radians(90.833)) / (c(la) * c(de)) - math.tan(la) * math.tan(de))); noon = 720 - 4 * lon - eq
    return (noon - 4 * h) / 60 + off, (noon + 4 * h) / 60 + off
if __name__ == "__main__":
    os.makedirs(out, exist_ok=True); lat, lon = conf()
    base = Layer(); base.over(GLASS, cl(.5 - (np.hypot(X - C, Y - C) - (R + 14 * K)) / (10 * K)) * .7)      # soft dark glass, so it reads on any wallpaper
    for i in range(96):
        big = i % 24 == 0; a = i * 3.75; n = 186 - (17 if big else 8)
        base.spoke(a, n - 1, 187, *(2 * [4.2 if big else 3.2]), BLACK, .38); base.spoke(a, n, 186, *(2 * [2 if big else 1.3]), WHITE if big else PURPLE, .95 if big else .8)
    for k in range(37):                                       # daylight changes slowly: one drawing for every ten days
        l = Layer(); l.p = base.p.copy(); r, s = sun(k * 10 + 5, lat, lon); a0, a1 = (r - 6) * 15, (s - 6) * 15
        l.arc(161, 4.5, a0, a1, BLACK, .38); l.arc(161, 2, a0, a1, AMBER, .9); l.save("face-%02d.png" % k)
    n = Layer(); n.spoke(0, 74, 156, 10, 2, BLACK, .5); n.spoke(0, 76, 153, 7, .3, AMBER, 1); n.save("needle.png")
    h = Layer(); h.hexagon(74, AMBER, .78); h.save("center.png")

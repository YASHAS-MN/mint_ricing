#!/usr/bin/env python3
"""Draws the login screen background: a quiet compass ring around the password box. No needle and no time, because the picture cannot move."""
import math, os, sys, numpy as np
from PIL import Image
W, H, CX, CY = 1920, 1080, 960, int(sys.argv[2]) if len(sys.argv) > 2 else 540
R = 300; PURPLE, GOLD, WHITE, VIOLET = (.77,.70,1), (1,.73,.42), (1,1,1), (.42,.24,.78)
Y, X = np.mgrid[0:H, 0:W] + .5; px, py = X - CX, Y - CY; r = np.hypot(px, py); cl = lambda v: np.clip(v, 0, 1)
im = np.zeros((H, W, 3)) + np.array([.030, .021, .052])
def over(c, a):
    global im; im = im * (1 - a[..., None]) + np.array(c) * a[..., None]
over(VIOLET, .30 * np.exp(-(r / 520) ** 2)); over((.02,.014,.036), .62 * cl((r - 420) / 700))      # one soft violet light behind the ring
over((.035,.03,.07), .55 * cl(.5 - (r - R + 26) / 40))
def spoke(deg, r0, r1, w, c, al):
    t = math.radians(deg); dx, dy = math.sin(t), -math.cos(t); q = px * dx + py * dy - r0; d = abs(px * dy - py * dx); over(c, cl(.5 - np.maximum(d - w / 2, np.maximum(-q, q - r1 + r0))) * al)
for i in range(120):
    big = i % 30 == 0; mid = i % 10 == 0; spoke(i * 3, R - (24 if big else 14 if mid else 9), R, 2.4 if big else 1.5, WHITE if big else PURPLE, .95 if big else .8 if mid else .5)
over(PURPLE, cl(1.1 - abs(r - R + 40)) * .22)
t = np.degrees(np.arctan2(px, -py)); over(GOLD, cl(1.6 - abs(r - R + 40)) * cl((38 - abs(t)) * 4 + .5) * .9)       # one short gold arc at north
rng = np.random.default_rng(1); im += (rng.random((H, W, 1)) - .5) / 200                            # fine grain, so the dark gradient shows no bands
Image.fromarray((cl(im) * 255 + .5).astype("uint8")).save(sys.argv[1], optimize=True)

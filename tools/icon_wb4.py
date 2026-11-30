#!/usr/bin/env python3
"""icon_wb4.py - the icons for systems without colour icons (3.0 and 3.1):
four Workbench colours, 48x24 because pixels there are twice as tall as wide
(640x256, 640x200), drawn on their own: flat, no dithering.
  icon_wb4.py <out.png>     a look at all of them"""
import sys, math
from PIL import Image
W, H = 48, 24
G, K, WH, B = 0, 1, 2, 3                       # grey, black, white, blue
PAL = [(149, 149, 149), (0, 0, 0), (255, 255, 255), (59, 103, 162)]

class C:
    def __init__(s): s.p = [[None] * W for _ in range(H)]
    def set(s, x, y, c):
        if 0 <= x < W and 0 <= y < H: s.p[y][x] = c
    def rect(s, x0, y0, x1, y1, c, edge=None):
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                s.set(x, y, edge if edge is not None and (x in (x0, x1) or y in (y0, y1)) else c)
    def bevel(s, x0, y0, x1, y1, c):
        s.rect(x0, y0, x1, y1, c, K)
        for x in range(x0 + 1, x1): s.set(x, y0 + 1, WH)
        for y in range(y0 + 1, y1): s.set(x0 + 1, y, WH)
    def ball(s, cx, cy, r, rot=0.0):
        """r in x pixels; half as many rows, the pixels are twice as tall"""
        m, old = set(), [r_[:] for r_ in s.p]
        for y in range(H):
            for x in range(W):
                dx, dy = (x + 0.5 - cx) / r, (y + 0.5 - cy) * 2 / r
                d2 = dx * dx + dy * dy
                if d2 > 1: continue
                nz = math.sqrt(1 - d2); t = 0.4
                ty = dy * math.cos(t) - nz * math.sin(t); tz = dy * math.sin(t) + nz * math.cos(t)
                cell = math.floor((math.atan2(dx, tz) + 0.3 + rot) / (math.pi / 4)) + math.floor(math.asin(max(-1, min(1, ty))) / (math.pi / 4))
                s.set(x, y, B if cell & 1 else WH); m.add((x, y))
        for y in range(H):                     # no one-pixel spikes at the poles
            row = [q for q in m if q[1] == y]
            if len(row) <= 4:
                for q in row: s.p[y][q[0]] = old[y][q[0]]; m.discard(q)
        for (x, y) in m:
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                if (x + dx, y + dy) not in m: s.set(x + dx, y + dy, K)
    def rings(s, cx, cy, radii, a0=-62, a1=-8, c=K):
        for r in radii:
            for y in range(H):
                for x in range(W):
                    dx, dy = x + 0.5 - cx, (y + 0.5 - cy) * 2
                    d = math.hypot(dx, dy); a = math.degrees(math.atan2(dy, dx))
                    if abs(d - r) < 1.15 and a0 <= a <= a1: s.set(x, y, c)
    def image(s, sx=1, sy=1):
        im = Image.new('RGBA', (W, H), (0, 0, 0, 0))
        for y in range(H):
            for x in range(W):
                if s.p[y][x] is not None: im.putpixel((x, y), PAL[s.p[y][x]] + (255,))
        return im.resize((W * sx, H * sy), Image.NEAREST)

def program(sel):
    c = C()
    c.rings(19, 12.5, [20, 26], -62, -8, B if sel else K)
    if sel: c.rings(19, 12.5, [26], -62, -8, WH); c.rings(19, 12.5, [20], -62, -8, WH)
    c.ball(17.5, 13, 14, math.pi / 4 if sel else 0)
    return c

def drawer(sel):
    c = C()
    c.rect(6, 7, 41, 16, K)
    c.ball(24, 9.5, 11, math.pi / 4 if sel else 0)
    y = 13 + (1 if sel else 0)
    c.bevel(2, y, 45, y + 8, G)
    c.rect(9, y + 3, 24, y + 5, WH, K)
    for x in range(11, 22, 2): c.set(x, y + 4, B)
    c.rect(29, y + 3, 40, y + 5, B, K)
    return c

def guide(sel):
    c = C()
    c.rect(12, 4, 42, 22, WH, K)
    for x in (39, 41):
        for y in range(6, 22): c.set(x, y, K if y % 2 else WH)
    for x in range(13, 42): c.set(x, 21, G)
    c.rect(7, 1, 38, 20, B, K)
    for y in range(2, 20): c.set(10, y, K)
    for x in range(8, 10):
        c.set(x, 4, WH); c.set(x, 17, WH)
    c.ball(24.5, 9.5, 9.6, math.pi / 4 if sel else 0)
    for x in range(15, 35): c.set(x, 17, WH)
    return c

def install(sel):
    c = C()
    c.rect(5, 1, 42, 22, B, K)
    c.set(42, 1, None); c.set(41, 1, K); c.set(42, 2, K)
    c.rect(13, 1, 34, 7, K)
    o = 4 if sel else 0
    c.rect(14 + o, 1, 33 + o if not sel else 34, 7, WH, K)
    c.rect(25 + (o // 2), 3, 28 + (o // 2), 5, K)
    c.rect(9, 10, 38, 22, WH, K)
    c.ball(24, 16.5, 8.4, math.pi / 4 if sel else 0)
    for x in list(range(11, 16)) + list(range(33, 37)): c.set(x, 20, G)
    return c

ALL = {'program': program, 'drawer': drawer, 'guide': guide, 'install': install}
if __name__ == '__main__':
    out = sys.argv[1]
    S = Image.new('RGB', (4 * 420 + 20, 2 * 220), (149, 149, 149))
    for i, f in enumerate(ALL.values()):
        for s in (0, 1):
            im = f(bool(s)).image(4, 8); S.paste(im, (10 + i * 420 + s * 208, 10), im)     # as on a 640x256 screen
            im = f(bool(s)).image(4, 4); S.paste(im, (10 + i * 420 + s * 208, 230), im)    # on a screen with square pixels
    S.save(out)

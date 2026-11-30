#!/usr/bin/env python3
"""icon_art.py - the BoingCast icon, old-school: pixel art set pixel by pixel
at 48x48, with fixed palette ramps, a one-pixel outline and ordered dithering
(no smoothing, no anti-aliasing, every pixel placed on purpose).
  ball   a checkered ball sending rings to the upper right
  mast   a broadcast mast with a ball on top and rings
  desk   an Amiga-style computer whose screen sends rings out
  drawer, guide, install   the ball in a drawer, on a manual, on a disk
  icon_art.py <variant> <out.png>"""
import math, sys
from PIL import Image

N = 48
OUT = (22, 20, 36)          # outline
# the classic 4x4 Bayer matrix for ordered dithering
BAYER = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]

# ramps, dark to light
BLUE = [(24, 40, 96), (36, 72, 160), (60, 118, 214), (110, 168, 240), (184, 216, 252)]
WHITE = [(96, 100, 122), (150, 154, 172), (204, 206, 218), (236, 238, 244), (255, 255, 255)]
ORANGE = [(122, 46, 16), (196, 86, 22), (238, 136, 36), (255, 186, 80), (255, 230, 160)]
BEIGE = [(96, 84, 66), (150, 136, 108), (196, 184, 156), (226, 218, 196), (246, 242, 230)]
GREY = [(52, 54, 66), (84, 88, 104), (124, 128, 146), (170, 174, 190), (214, 216, 226)]
GREEN = [(20, 60, 40), (30, 110, 70), (60, 170, 100), (130, 220, 150), (210, 250, 220)]


# a 48x48 canvas of colours (None = transparent)
class Pix:
    def __init__(self):
        self.p = [[None] * N for _ in range(N)]

    def set(self, x, y, c):
        if 0 <= x < N and 0 <= y < N:
            self.p[y][x] = c

    def get(self, x, y):
        return self.p[y][x] if 0 <= x < N and 0 <= y < N else None

    def outline(self, mask):
        """a dark pixel around every pixel in mask that borders empty space"""
        out = []
        for (x, y) in mask:
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                q = (x + dx, y + dy)
                if q not in mask and self.get(*q) is None:
                    out.append(q)
        for q in out:
            self.set(*q, OUT)

    def image(self):
        im = Image.new("RGBA", (N, N), (0, 0, 0, 0))
        for y in range(N):
            for x in range(N):
                c = self.p[y][x]
                if c is not None:
                    im.putpixel((x, y), c + (255,) if len(c) == 3 else c)
        return im


def shade(ramp, v, x, y):
    """v in 0..1 to a ramp colour, dithered between neighbouring steps"""
    v = max(0.0, min(0.999, v)) * (len(ramp) - 1)
    i = int(v)
    f = v - i
    t = 0.5 + ((BAYER[y & 3][x & 3] + 0.5) / 16 - 0.5) * 0.45   # dither only near a step
    return ramp[min(len(ramp) - 1, i + (1 if f > t else 0))]


# Lambert lighting from the upper left, slightly towards the viewer
def light(nx, ny, nz):
    lx, ly, lz = -0.5, -0.62, 0.6
    l = math.sqrt(lx * lx + ly * ly + lz * lz)
    return max(0.0, (nx * lx + ny * ly + nz * lz) / l)


def ball(pix, cx, cy, r, ramps=(BLUE, WHITE), rot=0.35, tilt=0.38, squares=8):
    """a lit sphere with a checker pattern; squares around the equator. The
    Boing ball's spirit: longitude/latitude cells, tilted and turned."""
    mask = set()
    for y in range(N):
        for x in range(N):
            dx, dy = (x + 0.5 - cx) / r, (y + 0.5 - cy) / r
            d2 = dx * dx + dy * dy
            if d2 > 1:
                continue
            nz = math.sqrt(1 - d2)
            ty = dy * math.cos(tilt) - nz * math.sin(tilt)
            tz = dy * math.sin(tilt) + nz * math.cos(tilt)
            lon = math.atan2(dx, tz) + rot
            lat = math.asin(max(-1, min(1, ty)))
            cell = int(math.floor(lon / (2 * math.pi / squares))) + int(math.floor(lat / (math.pi / (squares / 2))))
            ramp = ramps[cell & 1]
            b = 0.14 + 0.86 * light(dx, dy, nz)
            # rim light on the shadow side, from the rings
            if d2 > 0.72 and dx > 0.15 and dy > -0.2:
                b = max(b, 0.42)
            # keep the two colours apart: blue stays below the top step,
            # white stays above the bottom one
            b = b * 0.78 if cell & 1 == 0 else 0.3 + 0.7 * b
            pix.set(x, y, shade(ramp, b, x, y))
            mask.add((x, y))
    hx, hy = int(cx - 0.42 * r), int(cy - 0.48 * r)
    for (x, y) in ((hx, hy), (hx + 1, hy), (hx, hy + 1)):
        if (x, y) in mask:
            pix.set(x, y, (255, 255, 255))
    pix.outline(mask)
    return mask


def rings(pix, cx, cy, radii, a0, a1, width=2, ramp=ORANGE):
    """crisp arcs from angle a0 to a1 (degrees, 0 = right, negative = up)"""
    mask = set()
    for r in radii:
        for y in range(N):
            for x in range(N):
                dx, dy = x + 0.5 - cx, y + 0.5 - cy
                d = math.hypot(dx, dy)
                a = math.degrees(math.atan2(dy, dx))
                if a < a0:
                    a += 360
                if r - width / 2 <= d < r + width / 2 and a0 <= a <= a1:
                    mask.add((x, y))
                    pix.set(x, y, ramp[3] if d < r else ramp[2])
    pix.outline(mask)
    return mask


# a translucent elliptic drop shadow: solid in the middle, checkered at the edge
def shadow(pix, cx, cy, rx, ry):
    for y in range(N):
        for x in range(N):
            dx, dy = (x + 0.5 - cx) / rx, (y + 0.5 - cy) / ry
            d = dx * dx + dy * dy
            if d <= 1 and pix.get(x, y) is None and (d < 0.55 or (x + y) & 1 == 0):
                pix.set(x, y, (0, 0, 0, 90))


# Bresenham, the way the blitter would draw it
def line(pix, x0, y0, x1, y1, c, mask=None):
    dx, dy = abs(x1 - x0), -abs(y1 - y0)
    sx, sy = (1 if x0 < x1 else -1), (1 if y0 < y1 else -1)
    e = dx + dy
    while True:
        pix.set(x0, y0, c)
        if mask is not None:
            mask.add((x0, y0))
        if x0 == x1 and y0 == y1:
            break
        e2 = 2 * e
        if e2 >= dy:
            e += dy
            x0 += sx
        if e2 <= dx:
            e += dx
            y0 += sy


# a bevelled box: light top/left edge, dark bottom/right, shaded inside
def box(pix, x0, y0, x1, y1, ramp, mask):
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            if x == x0 or y == y0:
                c = ramp[4]
            elif x == x1 or y == y1:
                c = ramp[1]
            else:
                c = shade(ramp, 0.85 - 0.5 * (y - y0) / max(1, y1 - y0), x, y)
            pix.set(x, y, c)
            mask.add((x, y))


def v_ball(selected=False):
    """the program icon; selected: the ball turned by one square, the rings lit"""
    p = Pix()
    shadow(p, 18, 42, 13, 3.2)
    ring_ramp = [ORANGE[1], ORANGE[2], ORANGE[3], ORANGE[4], (255, 250, 220)] if selected else ORANGE
    rings(p, 19, 25, [19, 25, 31], -62, -8, ramp=ring_ramp)
    ball(p, 18, 26, 13.5, squares=8, rot=0.3 + (2 * math.pi / 8 if selected else 0), tilt=0.42)
    return p.image()


# a lattice mast, the ball on top, rings to both sides
def v_mast():
    p = Pix()
    shadow(p, 20, 45, 12, 2.2)
    m = set()
    top, base = 15, 44
    for y in range(top, base + 1):
        half = 1 + (y - top) * 9 // (base - top)
        p.set(20 - half, y, GREY[3]); m.add((20 - half, y))
        p.set(20 + half, y, GREY[1]); m.add((20 + half, y))
    y, k = top + 2, 0
    while y < base - 2:
        h0 = 1 + (y - top) * 9 // (base - top)
        y1 = min(base, y + 5)
        h1 = 1 + (y1 - top) * 9 // (base - top)
        if k & 1:
            line(p, 20 - h0, y, 20 + h1, y1, GREY[2], m)
        else:
            line(p, 20 + h0, y, 20 - h1, y1, GREY[2], m)
        line(p, 20 - h1, y1, 20 + h1, y1, GREY[2], m)
        y, k = y1, k + 1
    for x in range(8, 33):
        p.set(x, base, GREY[0]); m.add((x, base))
    p.outline(m)
    rings(p, 20, 10, [12, 18, 24], -70, 10)
    rings(p, 20, 10, [12, 18, 24], 170, 250)
    ball(p, 20, 10, 6.5, rot=0.2, squares=6)
    return p.image()


# the desk computer: beige box, blue screen with a green wave, keyboard
def v_desk():
    p = Pix()
    shadow(p, 22, 45, 20, 2.2)
    m = set()
    box(p, 3, 9, 27, 30, BEIGE, m)
    for y in range(12, 27):
        for x in range(6, 25):
            p.set(x, y, shade(BLUE, 0.15 + 0.35 * (26 - y) / 14, x, y))
    for x in range(7, 24):
        yy = 19 + int(round(4 * math.sin((x - 7) * 0.75) * math.exp(-((x - 15) ** 2) / 60)))
        p.set(x, yy, GREEN[3])
        p.set(x, yy + 1, GREEN[1])
    p.set(23, 28, ORANGE[3])
    box(p, 11, 31, 19, 32, BEIGE, m)
    box(p, 1, 34, 31, 41, BEIGE, m)
    for ky in (36, 38):
        for kx in range(3, 30, 3):
            p.set(kx, ky, BEIGE[1]); p.set(kx + 1, ky, BEIGE[1])
    for kx in range(9, 23):
        p.set(kx, 40, BEIGE[1])
    p.outline(m)
    rings(p, 26, 12, [8, 13, 18], -60, 20)
    return p.image()

# ---------------------------------------------------------------- the family
# the drawer, the manual and the installer: the ball in three other places

PAPER = [(150, 140, 120), (196, 186, 164), (226, 218, 200), (244, 240, 228), (255, 253, 246)]
NAVY = [(18, 26, 70), (28, 46, 112), (44, 74, 160), (74, 116, 206), (130, 170, 236)]


def fill(p, pts, m, f):
    for (x, y) in pts:
        p.set(x, y, f(x, y))
        m.add((x, y))


def rect(x0, y0, x1, y1):
    return [(x, y) for y in range(y0, y1 + 1) for x in range(x0, x1 + 1)]


def inked_ball(p, *a, **k):
    """the ball with its outline also where it lies on something"""
    for (x, y) in (m := ball(p, *a, **k)):
        for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            if (x + dx, y + dy) not in m:
                p.set(x + dx, y + dy, OUT)


def v_drawer(selected=False):
    """beige desk drawer pulled out, the ball lying in it"""
    p = Pix(); shadow(p, 24, 45, 21, 2.2)
    m = set()
    # back panel and the dark inside
    fill(p, rect(6, 17, 41, 33), m, lambda x, y: shade(BEIGE, 0.5, x, y) if y < 19 or x in (6, 41) else shade([OUT, BEIGE[0], BEIGE[0], BEIGE[1], BEIGE[1]], 0.15 + 0.4 * (y - 19) / 14, x, y))
    p.outline(m)
    if selected: rings(p, 25, 18, [14, 19], -70, -14, ramp=ORANGE)
    inked_ball(p, 24, 21, 10.5, squares=8, rot=0.3 + (0.78 if selected else 0), tilt=0.42)
    # front panel over the ball
    f = set(); y0 = 27 + (2 if selected else 0)
    box(p, 2, y0, 45, y0 + 16, BEIGE, f)
    for x in range(4, 44): p.set(x, y0 + 2, BEIGE[2])
    # label frame and grip
    fill(p, rect(9, y0 + 4, 24, y0 + 9), f, lambda x, y: PAPER[4] if 10 <= x <= 23 and y0 + 5 <= y <= y0 + 8 else GREY[1])
    for x in range(11, 22, 1):
        if x % 5 != 0: p.set(x, y0 + 6, BLUE[1])
        if x < 18 and x % 4: p.set(x, y0 + 7, BLUE[2])
    fill(p, rect(29, y0 + 6, 41, y0 + 10), f, lambda x, y: GREY[4] if y == y0 + 6 else (GREY[0] if y == y0 + 10 else shade(GREY, 0.75 - 0.15 * (y - y0 - 6), x, y)))
    for x in range(29, 42): p.set(x, y0 + 11, BEIGE[0])
    p.outline(f)
    return p.image()


def v_guide(selected=False):
    """a bound manual in three quarter view, the ball on the cover"""
    p = Pix(); shadow(p, 25, 45, 18, 2.2); m = set()
    # pages at the right and bottom
    for k in range(5):
        fill(p, [(38 + k, y) for y in range(6 + k, 42 + (1 if k < 4 else 0))], m, lambda x, y: PAPER[4] if (y + x) % 3 else PAPER[1])
    for k in range(4):
        fill(p, [(x, 40 + k) for x in range(10, 42)], m, lambda x, y: PAPER[3] if y % 2 else PAPER[1])
    c = set()
    box(p, 8, 4, 37, 39, NAVY, c)
    fill(p, rect(8, 4, 11, 39), c, lambda x, y: shade(NAVY, 0.15 + 0.12 * (x - 8), x, y))
    for y in (7, 8, 35, 36):
        for x in range(8, 12): p.set(x, y, ORANGE[3] if y in (7, 35) else ORANGE[1])
    # title rule
    for x in range(15, 35): p.set(x, 32, ORANGE[3]); p.set(x, 33, ORANGE[1])
    for x in list(range(17, 24)) + list(range(25, 33)): p.set(x, 35, WHITE[2])
    p.outline(m | c)
    if selected: rings(p, 25, 18, [11, 15], -64, -10)
    inked_ball(p, 24.5, 19, 9, squares=8, rot=0.3 + (0.78 if selected else 0), tilt=0.42)
    return p.image()


def v_install(selected=False):
    """3.5 inch disk with the ball on its label"""
    p = Pix(); shadow(p, 24, 45, 19, 2.2); m = set()
    body = [(x, y) for (x, y) in rect(5, 4, 42, 43) if not (x > 38 and y < 8 and (x - 38) > (y - 4))]
    fill(p, body, m, lambda x, y: NAVY[4] if (x == 5 or y == 4) else (NAVY[0] if (x == 42 or y == 43) else shade(NAVY, 0.6 - 0.25 * (y - 4) / 40, x, y)))
    sx = 4 if selected else 0
    fill(p, rect(13, 4, 34, 16), m, lambda x, y: NAVY[0])
    fill(p, rect(14 + sx, 4, 33 + sx, 15), m, lambda x, y: GREY[4] if x == 14 + sx else (GREY[1] if x == 33 + sx or y == 15 else shade(GREY, 0.9 - 0.3 * (x - 14) / 20, x, y)))
    fill(p, rect(25 + sx, 6, 29 + sx, 13), m, lambda x, y: OUT if x < 29 + sx else GREY[0])
    fill(p, rect(9, 20, 38, 43), m, lambda x, y: shade(PAPER, 0.97 - 0.2 * (y - 20) / 23, x, y) if y > 22 else ORANGE[3 - (y - 20) // 2])
    for x in range(11, 37):
        if x % 6: p.set(x, 41, GREY[2])
    p.set(7, 41, OUT); p.set(8, 41, OUT); p.set(7, 40, OUT); p.set(8, 40, OUT)
    p.outline(m)
    inked_ball(p, 24, 32, 7.8, squares=8, rot=0.3 + (0.78 if selected else 0), tilt=0.42)
    return p.image()


def render(variant, selected=False):
    if variant in ("mast", "desk"):
        return {"mast": v_mast, "desk": v_desk}[variant]()
    return {"ball": v_ball, "drawer": v_drawer, "guide": v_guide, "install": v_install}[variant](selected)


if __name__ == "__main__":
    render(sys.argv[1]).save(sys.argv[2])

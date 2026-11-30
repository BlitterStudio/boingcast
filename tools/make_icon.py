#!/usr/bin/env python3
"""make_icon.py - Workbench icons, forged byte by byte.

Write a Workbench icon (.info) with the BoingCast artwork (icon_art.py):
an OS 3.5+ colour icon (GlowIcon: FORM ICON with FACE and two IMAG chunks,
normal and selected) and, for older systems, the same picture as a planar
image in the 4-colour Workbench palette.
  make_icon.py tool|project <out.info> [default_tool|-] [tooltype ...]"""
import os, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from icon_art import render, N  # noqa: E402

WB4 = [(170, 170, 170), (0, 0, 0), (255, 255, 255), (102, 136, 187)]
BAYER = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]


# ---------------------------------------------------------------- planar

def wb4_colour(r, g, b, t):
    """grey 0, black 1, white 2, blue 3: by hue and lightness, with the
    orange rings kept white so they still read on 4 colours"""
    lum = (r * 3 + g * 6 + b) / 10
    if lum < 45:
        return 1
    if r > b + 60:                                     # orange
        return 2 if lum > 110 else 1
    if b > r + 40:                                     # blue
        if lum > 205:
            return 2
        return 3 if lum > 70 + 40 * t else 1
    if lum > 200:                                      # white and greys
        return 2
    return 2 if lum > 150 + 50 * t else 0

def planar(img):
    """the picture in the 4 Workbench colours, transparent -> colour 0"""
    pix = [[0] * N for _ in range(N)]
    for y in range(N):
        for x in range(N):
            r, g, b, a = img.getpixel((x, y))
            if a < 128:
                continue
            pix[y][x] = wb4_colour(r, g, b, BAYER[y & 3][x & 3] / 16)
    words = (N + 15) // 16
    planes = b""
    for plane in range(2):
        for y in range(N):
            row = 0
            for x in range(words * 16):
                row = (row << 1) | (((pix[y][x] >> plane) & 1) if x < N else 0)
            planes += row.to_bytes(words * 2, "big")
    return struct.pack(">hhhhhIBBI", 0, 0, N, N, 2, 1, 3, 0, 0) + planes


# ---------------------------------------------------------------- GlowIcon

def rle(values, depth):
    """IFF ICON run-length coding over depth-bit values, as a bit stream"""
    bits = []

    def put(v, n):
        for i in range(n - 1, -1, -1):
            bits.append((v >> i) & 1)

    i, n = 0, len(values)
    while i < n:
        run = 1
        while i + run < n and run < 128 and values[i + run] == values[i]:
            run += 1
        if run >= 3:
            put(257 - run, 8)
            put(values[i], depth)
            i += run
            continue
        lit = []
        while i < n and len(lit) < 128:
            run = 1
            while i + run < n and run < 3 and values[i + run] == values[i]:
                run += 1
            if run >= 3:
                break
            lit.append(values[i])
            i += 1
        put(len(lit) - 1, 8)
        for v in lit:
            put(v, depth)
    while len(bits) % 8:
        bits.append(0)
    return bytes(int("".join(map(str, bits[k:k + 8])), 2) for k in range(0, len(bits), 8))


# one IFF chunk, padded to an even length
def chunk(cid, data):
    pad = b"\0" if len(data) & 1 else b""
    return cid + struct.pack(">I", len(data)) + data + pad


# FORM ICON: FACE (size, palette size), then one IMAG per state with a shared
# palette and RLE pixels at the smallest depth that holds all colours
def glowicon(normal, selected):
    palette = [(0, 0, 0)]                      # index 0: transparent
    index = {}
    imgs = []
    for img in (normal, selected):
        vals = []
        for y in range(N):
            for x in range(N):
                r, g, b, a = img.getpixel((x, y))
                if a < 128:
                    vals.append(0)
                    continue
                c = (r, g, b)
                if c not in index:
                    index[c] = len(palette)
                    palette.append(c)
                vals.append(index[c])
        imgs.append(vals)
    if len(palette) > 256:
        raise SystemExit("too many colours: %d" % len(palette))
    depth = max(1, (len(palette) - 1).bit_length())
    pal = b"".join(bytes(c) for c in palette)
    face = struct.pack(">BBBBH", N - 1, N - 1, 0, 0x11, len(pal) - 1)
    body = b"ICON" + chunk(b"FACE", face)
    for vals in imgs:
        data = rle(vals, depth)
        hdr = struct.pack(">BBBBBBHH", 0, len(palette) - 1, 0x03, 1, 0, depth, len(data) - 1, len(pal) - 1)
        body += chunk(b"IMAG", hdr + data + pal)
    return b"FORM" + struct.pack(">I", len(body)) + body


# ---------------------------------------------------------------- DiskObject

# a DiskObject string: 32-bit length (with the NUL), then the bytes
def string(s):
    b = s.encode("latin-1") + b"\0"
    return struct.pack(">I", len(b)) + b


# DiskObject (magic 0xE310, version 1) with its Gadget, the two planar images,
# default tool, tool types, and the GlowIcon chunk glued to the end
def main():
    kind, out = sys.argv[1], sys.argv[2]
    default_tool = sys.argv[3] if len(sys.argv) > 3 and sys.argv[3] != "-" else None
    tooltypes = sys.argv[4:]
    normal, selected = render("ball"), render("ball", True)
    do_type = {"drawer": 2, "tool": 3}.get(kind, 4)                  # WBDRAWER / WBTOOL / WBPROJECT
    gadget = struct.pack(">IhhhhHHHIIIIIHI", 0, 0, 0, N, N + 1, 0x0004 | 0x0002, 0x0003, 0x0001,
                         1, 1, 0, 0, 0, 0, 1)                         # GADGIMAGE|GADGHIMAGE, user data 1 = OS2
    dobj = struct.pack(">HH", 0xE310, 1) + gadget
    dobj += struct.pack(">BBIIiiIIi", do_type, 0, 1 if default_tool else 0, 1 if tooltypes else 0,
                        -2147483648, -2147483648, 1 if kind == "drawer" else 0, 0, 16384)
    if kind == "drawer":                       # DrawerData: the window (a NewWindow), then its scroll position
        dobj += struct.pack(">hhhhBBIIIIIIIhhHHH", 40, 30, 480, 220, 255, 255, 0, 0x0240027F,
                            0, 0, 0, 0, 0, 94, 65, 0xFFFF, 0xFFFF, 1) + struct.pack(">ii", 0, 0)
    data = dobj + planar(normal) + planar(selected)
    if default_tool:
        data += string(default_tool)
    if tooltypes:
        data += struct.pack(">I", (len(tooltypes) + 1) * 4)
        for t in tooltypes:
            data += string(t)
    if kind == "drawer":
        data += struct.pack(">IH", 1, 1)      # OS2: show icons, view by icon
    data += glowicon(normal, selected)
    open(out, "wb").write(data)


if __name__ == "__main__":
    main()

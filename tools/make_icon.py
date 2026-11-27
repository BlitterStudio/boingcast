#!/usr/bin/env python3
"""Write a Workbench icon (.info, OS 2.x/3.x DiskObject with a planar image)
showing the BoingCast speaker in the 4-colour Workbench palette.
  make_icon.py tool|project <out.info> [default_tool] [tooltype ...]"""
import struct, sys

SPEAKER = ["...#....#.", "..##.#...#", "####..#..#", "####.#.#.#",
           "####.#.#.#", "####..#..#", "..##.#...#", "...#....#."]
SCALE, W, H = 3, 36, 28


def image_planes(selected):
    # colour 1 (black) for the speaker body, 3 (blue) for the waves; on
    # select the body turns white (2)
    pix = [[0] * W for _ in range(H)]
    for y, row in enumerate(SPEAKER):
        for x, c in enumerate(row):
            if c != "#":
                continue
            col = (2 if selected else 1) if x < 5 else 3
            for dy in range(SCALE):
                for dx in range(SCALE):
                    pix[2 + y * SCALE + dy][3 + x * SCALE + dx] = col
    words = (W + 15) // 16
    planes = b""
    for plane in range(2):
        for y in range(H):
            row = 0
            for x in range(words * 16):
                bit = (pix[y][x] >> plane) & 1 if x < W else 0
                row = (row << 1) | bit
            planes += row.to_bytes(words * 2, "big")
    return planes


def image(selected):
    hdr = struct.pack(">hhhhhIBBI", 0, 0, W, H, 2, 1, 3, 0, 0)    # ImageData != 0, PlanePick 3
    return hdr + image_planes(selected)


def string(s):
    b = s.encode("latin-1") + b"\0"
    return struct.pack(">I", len(b)) + b


def main():
    kind, out = sys.argv[1], sys.argv[2]
    default_tool = sys.argv[3] if len(sys.argv) > 3 and sys.argv[3] != "-" else None
    tooltypes = sys.argv[4:]
    do_type = 3 if kind == "tool" else 4                              # WBTOOL / WBPROJECT
    gadget = struct.pack(">IhhhhHHHIIIIIHI", 0, 0, 0, W, H + 1, 0x0004 | 0x0002, 0x0003, 0x0001,
                         1, 1, 0, 0, 0, 0, 1)                         # GADGIMAGE|GADGHIMAGE, user data 1 = OS2
    dobj = struct.pack(">HH", 0xE310, 1) + gadget
    dobj += struct.pack(">BBIIiiIIi", do_type, 0, 1 if default_tool else 0, 1 if tooltypes else 0,
                        -2147483648, -2147483648, 0, 0, 16384)
    data = dobj + image(False) + image(True)
    if default_tool:
        data += string(default_tool)
    if tooltypes:
        data += struct.pack(">I", (len(tooltypes) + 1) * 4)
        for t in tooltypes:
            data += string(t)
    open(out, "wb").write(data)


if __name__ == "__main__":
    main()

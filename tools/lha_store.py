#!/usr/bin/env python3
"""Write an LHA archive with stored (-lh0-) members, level-1 headers.
  lha_store.py <archive.lha> <base dir> <folder>
Every file below <base dir>/<folder> goes in with its path (Amiga style /).
Stored, not compressed: every LhA reads it, and it needs no foreign tool."""
import os, struct, sys, time


def crc16(data, crc=0):
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def dostime(t):
    lt = time.localtime(t)
    d = ((lt.tm_year - 1980) << 9) | (lt.tm_mon << 5) | lt.tm_mday
    s = (lt.tm_hour << 11) | (lt.tm_min << 5) | (lt.tm_sec // 2)
    return (d << 16) | s


def member(name, data, mtime):
    fname = name.encode("latin-1")
    ext = b""                                   # no extended headers (next size 0)
    # level 1: size, sum, method, skip size, orig size, time, 0x20, level, name len, name, crc, os id, next ext size
    body = b"-lh0-" + struct.pack("<IIIBB", len(data) + len(ext), len(data), dostime(mtime), 0x00, 1)   # attribute 0: plain rwed, no p bit
    body += bytes([len(fname)]) + fname + struct.pack("<H", crc16(data)) + b"A" + struct.pack("<H", 0)
    hsize = len(body)
    hsum = sum(body) & 0xFF
    return bytes([hsize, hsum]) + body + ext + data


def main():
    arc, base, folder = sys.argv[1:4]
    out = b""
    for dirpath, dirs, files in os.walk(os.path.join(base, folder)):
        dirs.sort()
        for f in sorted(files):
            p = os.path.join(dirpath, f)
            rel = os.path.relpath(p, base).replace(os.sep, "/")
            out += member(rel, open(p, "rb").read(), os.path.getmtime(p))
    open(arc, "wb").write(out + b"\0")
    print(arc, len(out), "bytes")


if __name__ == "__main__":
    main()

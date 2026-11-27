#!/usr/bin/env python3
"""Write a 44.1 kHz 16-bit stereo test WAV (3 s, or argv[3] seconds) and its raw PCM (little-endian)."""
import struct, sys, math
frames = 44100 * (int(sys.argv[3]) if len(sys.argv) > 3 else 3)
pcm = bytearray()
for i in range(frames):
    l = int(12000 * math.sin(i * 2 * math.pi * 440 / 44100)) + (i % 7) + 1
    r = ((i * 37) % 30000) - 15000 or 1
    pcm += struct.pack("<hh", l, r)
hdr = b"RIFF" + struct.pack("<I", 36 + len(pcm)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 2, 44100, 44100 * 4, 4, 16)
hdr += b"data" + struct.pack("<I", len(pcm))
open(sys.argv[1], "wb").write(hdr + pcm)
open(sys.argv[2], "wb").write(pcm)

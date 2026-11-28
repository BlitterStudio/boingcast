#!/usr/bin/env python3
"""compare_pcm.py - the bit-exact judge of the end-to-end run.

The received PCM must contain the sent PCM unchanged, not a single sample off:
leading and trailing silence are allowed (the stream starts and ends with
silent packets)."""
import sys
sent, got, name = open(sys.argv[1], "rb").read(), open(sys.argv[2], "rb").read(), sys.argv[3]
# skip the silent warm-up frames (4 bytes = one 16-bit stereo frame)
start = 0
while start + 4 <= len(got) and got[start:start + 4] == b"\0\0\0\0":
    start += 4
ok = got[start:start + len(sent)] == sent
print("%s: %s (%d of %d bytes, %d bytes of leading silence)" % (name, "ok" if ok else "MISMATCH",
      len(got) - start, len(sent), start))
sys.exit(0 if ok else 1)

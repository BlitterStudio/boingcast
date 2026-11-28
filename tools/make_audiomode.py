#!/usr/bin/env python3
"""make_audiomode.py - tells AHI who we are.

Write the AHI audio mode file for boingcast.audio (DEVS:AudioModes/BOINGCAST):
FORM AHIM with AUDN "boingcast" and one AUDM per mode. Tag values are read
from the AHI developer include devices/ahi.h."""
import re, struct, sys

hdr, out = sys.argv[1], sys.argv[2]
src = open(hdr, encoding="latin-1").read()
TAG_USER = 0x80000000
base = TAG_USER
# a tag id straight from the header, so no number is copied by hand
def tag(name):
    m = re.search(r"#define\s+%s\s+\(AHI_TagBase(R?)\+(\d+)\)" % name, src)
    if not m:
        raise SystemExit("tag not found: " + name)
    # AHI_TagBaseR marks tags whose data is an offset relative to the chunk
    return (base | (0x8000 if m.group(1) else 0)) + int(m.group(2))

# one IFF chunk, padded to an even length
def chunk(cid, data):
    data = bytes(data)
    pad = b"\0" if len(data) & 1 else b""
    return cid + struct.pack(">I", len(data)) + data + pad

# one AUDM: a tag list ending in TAG_DONE, with AHIDB_Name pointing at the
# name string right behind it (offset relative to the chunk)
def mode(audio_id, name):
    tags = [(tag("AHIDB_AudioID"), audio_id), (tag("AHIDB_Volume"), 1), (tag("AHIDB_Panning"), 1),
            (tag("AHIDB_Stereo"), 1), (tag("AHIDB_HiFi"), 0), (tag("AHIDB_MultTable"), 0)]
    n = len(tags) + 2                      # + AHIDB_Name + TAG_DONE
    name_off = n * 8
    body = b"".join(struct.pack(">II", t, v) for t, v in tags)
    body += struct.pack(">II", tag("AHIDB_Name"), name_off) + struct.pack(">II", 0, 0)
    body += name.encode("latin-1") + b"\0"
    return chunk(b"AUDM", body)

form = b"AHIM" + chunk(b"AUDN", b"boingcast\0")
form += mode(0x0B0C0001, "BoingCast: 44.1 kHz 16 bit stereo")
form += mode(0x0B0C0002, "BoingCast: 22 kHz 16 bit stereo")
open(out, "wb").write(b"FORM" + struct.pack(">I", len(form)) + form)

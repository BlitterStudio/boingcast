#!/usr/bin/env python3
"""vbcc_check.py - looks into what vbcc made of the sources.

vbcc (seen with 0.9i pre, -O1 and -O2) can lose the scale of an indexed
access: for a byte array, a[2 * i] comes out as (0,aN,dM.w*2) and
a[2 * i + 1] then as "addq #1,dM" and (0,aN,dM.w): the element i + 1, not
2 i + 1. Nothing warns, and the program runs. This script reads the
assembler vbcc writes with -S and reports every place where an index
register is used scaled, then bumped, then used again without a fresh load.

  vbcc_check.py file.s...     exit status 1 when a place is found"""
import re, sys

def scan(path):
    lines = open(path, errors="replace").read().split("\n")
    hits = []
    for i, l in enumerate(lines):
        m = re.search(r"\((-?\d+)?,?a\d,(d\d)\.[wl]\*([248])\)", l)
        if not m:
            continue
        r = m.group(2)
        for j in range(i + 1, min(i + 14, len(lines))):
            if re.search(r"^l\d+\s*$", lines[j]) or re.search(r"\b(jsr|bra|rts)\b", lines[j]):
                break
            if re.search(r"(move|lea|moveq|clr|ext)\S*\s+[^,]+,%s\s*$" % r, lines[j]):
                break                       # the register gets a new value
            if re.search(r"(addq|subq)\.[wl]\s+#\d,%s\s*$" % r, lines[j]):
                for k in range(j + 1, min(j + 5, len(lines))):
                    if re.search(r"^l\d+\s*$", lines[k]):
                        break
                    if re.search(r"a\d,%s\.[wl](\*\d)?\)" % r, lines[k]):
                        hits.append((i + 1, l.strip(), lines[j].strip(), lines[k].strip()))
                        break
                break
    return hits

bad = 0
for path in sys.argv[1:]:
    for line, a, b, c in scan(path):
        print("%s:%d: %s ; %s ; %s" % (path, line, a, b, c))
        bad = 1
sys.exit(bad)

#!/usr/bin/env python3
"""build_catalogs.py - one catalog per tongue, in one go.

Build every catalog: build_catalogs.py <outdir> <file.ct>...
Writes <outdir>/<language>/BoingCast.catalog for each translation."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from catalog import cmd_catalog, read_ct

out = sys.argv[1]
cd = os.path.join(os.path.dirname(__file__), "..", "locale", "BoingCast.cd")
for ct in sys.argv[2:]:
    lang = read_ct(ct)[0]["language"]
    os.makedirs(os.path.join(out, lang), exist_ok=True)
    cmd_catalog(cd, ct, os.path.join(out, lang, "BoingCast.catalog"))
print("catalogs:", len(sys.argv) - 2)

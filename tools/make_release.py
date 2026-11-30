#!/usr/bin/env python3
"""make_release.py - assembles the release, ready for the scene.

Stage the release folder and pack BoingCast.lha (not uploaded anywhere).
  make_release.py <build/amiga> <out dir>"""
import os, shutil, subprocess, sys

here = os.path.dirname(os.path.abspath(__file__))
root = os.path.dirname(here)
build, out = sys.argv[1], sys.argv[2]
stage = os.path.join(out, "BoingCast")
if os.path.isdir(stage):
    shutil.rmtree(stage)
os.makedirs(os.path.join(stage, "Devs", "AHI"))
os.makedirs(os.path.join(stage, "Devs", "AudioModes"))


# a .info file via make_icon.py: kind, default tool, tool types
def icon(kind, path, tool="-", *tt):
    subprocess.check_call([sys.executable, "-I", os.path.join(here, "make_icon.py"), kind, path, tool] + list(tt))


shutil.copy(os.path.join(build, "BoingCast"), stage)
icon("tool", os.path.join(stage, "BoingCast.info"), "-", "DONOTWAIT", "CX_POPKEY=ctrl alt b",
     "CX_PRIORITY=0", "(BUTTON=NO)", "(RECEIVER=LAST)", "(LOCALUNIT=1)", "(LOCALDELAY=SYNC)", "(APPICON=YES)")
shutil.copy(os.path.join(build, "BoingCastBench"), stage)
shutil.copy(os.path.join(build, "BoingCast.ppc"), stage)
shutil.copy(os.path.join(build, "boingcast.audio"), os.path.join(stage, "Devs", "AHI"))
shutil.copy(os.path.join(build, "BOINGCAST"), os.path.join(stage, "Devs", "AudioModes"))
shutil.copytree(os.path.join(build, "catalogs"), os.path.join(stage, "Catalogs"))
shutil.copy(os.path.join(root, "dist", "Install.installer"), os.path.join(stage, "Install"))
icon("project:install", os.path.join(stage, "Install.info"), "Installer", "APPNAME=BoingCast",   # by path: 3.1 has it in SYS:Utilities, 3.2 in SYS:System
     "MINUSER=AVERAGE")
shutil.copy(os.path.join(root, "dist", "BoingCast.guide"), stage)
icon("project:guide", os.path.join(stage, "BoingCast.guide.info"), "SYS:Utilities/MultiView")
for f in ("LICENSE", "NOTICE"):
    shutil.copy(os.path.join(root, f), stage)
shutil.copy(os.path.join(root, "licenses", "THIRD-PARTY-NOTICES.txt"), stage)
shutil.copy(os.path.join(root, "dist", "BoingCast.readme"), out)
icon("drawer", os.path.join(out, "BoingCast.info"))         # the drawer's own icon, beside it
arc = os.path.join(out, "BoingCast.lha")
if os.path.exists(arc):
    os.remove(arc)
subprocess.check_call([sys.executable, "-I", os.path.join(here, "lha_store.py"), arc, out, "BoingCast", "BoingCast.info"])
print("staged", stage, "and", arc)

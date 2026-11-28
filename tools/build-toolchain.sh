#!/bin/sh
# build-toolchain.sh - forge the vbcc cross toolchain for AmigaOS 68k from
# source: compiler, assembler, linker, the whole kit, no binaries from strangers.
#
#   VASM_TAR=vasm.tar.gz VLINK_TAR=vlink.tar.gz tools/build-toolchain.sh [prefix]
#
# prefix defaults to /opt/vbcc. Builds vbcc (m68k backend), vasm (Motorola
# syntax) and vlink from source and installs the m68k-amigaos target (startup
# code, C library, headers: 68k code that is linked, never run on the PC).
#
# vbcc comes from the mirror named on www.compilers.de, the target from
# Aminet. vasm and vlink are only offered on sun.hasenbraten.de, which does
# not serve scripted downloads: fetch vasm.tar.gz and vlink.tar.gz there with
# a browser once and pass their paths in VASM_TAR and VLINK_TAR.
set -eu

PREFIX=${1:-/opt/vbcc}
WORK=${WORK:-$(mktemp -d)}
VBCC_URL=http://www.ibaug.de/vbcc/vbcc.tar.gz
TARGET_URL=https://aminet.net/dev/c/vbcc_target_m68k-amiga.lha
: "${VASM_TAR:?set VASM_TAR to a downloaded vasm.tar.gz}"
: "${VLINK_TAR:?set VLINK_TAR to a downloaded vlink.tar.gz}"

mkdir -p "$WORK/src" "$PREFIX/bin" "$PREFIX/config" "$PREFIX/targets"
cd "$WORK/src"
curl -fsSL -o vbcc.tar.gz "$VBCC_URL"
curl -fsSL -o target.lha "$TARGET_URL"
cp "$VASM_TAR" vasm.tar.gz
cp "$VLINK_TAR" vlink.tar.gz
sha256sum vbcc.tar.gz target.lha vasm.tar.gz vlink.tar.gz | tee ../SHA256SUMS
for a in vbcc vasm vlink; do tar xzf $a.tar.gz; done

# vbcc: dtgen asks which host types match the target's. Its defaults are
# right for a little-endian 64-bit host, so every question gets Return (yes ''
# hammers the key for us).
( cd vbcc && mkdir -p bin && yes '' | make TARGET=m68k >/dev/null )
cp vbcc/bin/vbccm68k vbcc/bin/vc "$PREFIX/bin/"

( cd vasm && make CPU=m68k SYNTAX=mot >/dev/null )
cp vasm/vasmm68k_mot "$PREFIX/bin/"

( cd vlink && mkdir -p objects && make >/dev/null )
cp vlink/vlink "$PREFIX/bin/"

mkdir -p t && ( cd t && lha xq ../target.lha )
rm -rf "$PREFIX/targets/m68k-amigaos"
cp -R t/vbcc_target_m68k-amigaos/targets/m68k-amigaos "$PREFIX/targets/"

# the +aos68k config: how vc drives vbccm68k, vasm and vlink into Amiga hunks
T="$PREFIX/targets/m68k-amigaos"
cat > "$PREFIX/config/aos68k" <<CFG
-cc=vbccm68k -quiet %s -o= %s %s -O=%ld -I$T/include
-ccv=vbccm68k %s -o= %s %s -O=%ld -I$T/include
-as=vasmm68k_mot -quiet -Fhunk -nowarn=62 %s -o %s
-asv=vasmm68k_mot -Fhunk -nowarn=62 %s -o %s
-rm=rm -f %s
-rmv=rm %s
-ld=vlink -bamigahunk -x -Bstatic -Cvbcc -nostdlib -mrel $T/lib/startup.o %s %s -L$T/lib -lvc -o %s
-l2=vlink -bamigahunk -x -Bstatic -Cvbcc -nostdlib -mrel %s %s -L$T/lib -o %s
-ldv=vlink -bamigahunk -t -x -Bstatic -Cvbcc -nostdlib -mrel $T/lib/startup.o %s %s -L$T/lib -lvc -o %s
-l2v=vlink -bamigahunk -t -x -Bstatic -Cvbcc -nostdlib -mrel %s %s -L$T/lib -o %s
-ldnodb=-s -Rshort
-ul=-l%s
-cf=-F%s
-ml=500
-hunkdebug
-amiga-softfloat
CFG

echo "vbcc toolchain in $PREFIX; sources and checksums in $WORK"

#!/bin/sh
# End-to-end over real sockets: boingcast-pc plays a WAV to the Python fake
# receiver, which records what it decodes; the PCM must match bit for bit.
#   tests/e2e/run_e2e.sh <boingcast-pc binary> [mode...]   (ap1 transient)
set -eu
BIN=$1; shift
MODES=${*:-ap1 transient}
DIR=$(mktemp -d)
HERE=$(dirname "$0")
python3 -I "$HERE/make_wav.py" "$DIR/in.wav" "$DIR/in.pcm"
PORT=17000
for m in $MODES; do
    PORT=$((PORT + 1))
    python3 -I "$HERE/fake_receiver.py" --mode "$m" --port $PORT --out "$DIR/$m.pcm" > "$DIR/$m.log" 2>&1 &
    RX=$!
    i=0; while ! grep -q ready "$DIR/$m.log" 2>/dev/null; do i=$((i + 1)); [ $i -gt 50 ] && break; sleep 0.1; done
    if [ "$m" = ap1 ]; then ARGS="--airplay1"; else ARGS=""; fi
    BOINGCAST_STORE="$DIR/store" "$BIN" $ARGS --port $PORT 127.0.0.1 "$DIR/in.wav" > "$DIR/$m.cli" 2>&1 || true
    wait $RX || true
    python3 -I "$HERE/compare_pcm.py" "$DIR/in.pcm" "$DIR/$m.pcm" "$m" || { cat "$DIR/$m.log" "$DIR/$m.cli"; exit 1; }
done

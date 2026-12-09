#!/bin/sh
# run_e2e.sh - the full show, end-to-end over real sockets: boingcast-pc
# plays a WAV to the Python fake receiver, which records what it decodes; the
# PCM must match bit for bit. Close enough is not good enough.
#   tests/e2e/run_e2e.sh <boingcast-pc binary> [mode...]   (ap1 transient byname search lossy slow gone asleep cast castaes castrsa)
# lossy: every 10th audio send fails in the host; the CLI must report them.
# slow: audio sends are held to ~80/s (125 needed); the CLI must give up with
# "too slow" instead of streaming silence.
set -eu
BIN=$1; shift
MODES=${*:-ap1 transient byname search lossy slow gone asleep cast castaes castrsa}
DIR=$(mktemp -d)
HERE=$(dirname "$0")
python3 -I "$HERE/make_wav.py" "$DIR/in.wav" "$DIR/in.pcm"
PORT=17000
for m in $MODES; do
    PORT=$((PORT + 1))
    if [ "$m" = search ]; then
        # the search in steps (test_search, next to the CLI binary)
        python3 -I "$HERE/fake_mdns.py" --port 15354 --rx-port $PORT > "$DIR/mdns2.log" 2>&1 &
        MD=$!
        i=0; while ! grep -q ready "$DIR/mdns2.log" 2>/dev/null; do i=$((i + 1)); [ $i -gt 50 ] && break; sleep 0.1; done
        RC=0; "$(dirname "$BIN")/test_search" 127.0.0.1:15354 > "$DIR/search.tap" 2>&1 || RC=$?
        kill $MD 2>/dev/null || true
        [ $RC = 0 ] || { echo "search: failed"; cat "$DIR/search.tap"; exit 1; }
        echo "search: ok ($(tail -1 "$DIR/search.tap"))"
        continue
    fi
    if [ "$m" = cast ] || [ "$m" = castaes ] || [ "$m" = castrsa ]; then
        # Google Cast: TLS + CASTV2 to a fake receiver, which fetches the
        # HTTP stream and the cover; the PCM must match the WAV bit for bit
        # (after the silent lead-in); the title is the file name, which JSON
        # and UTF-8 must survive (Latin-1 in the file system, as on an Amiga).
        # castaes: a receiver that offers AES-128-GCM only (Windows' TLS)
        # castrsa: one with RSA key exchange only, no ECDHE (AirReceiver)
        CIPHER=ECDHE-RSA-CHACHA20-POLY1305
        [ "$m" = castaes ] && CIPHER=ECDHE-RSA-AES128-GCM-SHA256
        [ "$m" = castrsa ] && CIPHER=AES128-GCM-SHA256
        WAV="$DIR/$(printf 'Gr\374\337e "1" \134 x.wav')"
        cp "$DIR/in.wav" "$WAV"
        openssl req -x509 -newkey rsa:2048 -nodes -keyout "$DIR/k.pem" -out "$DIR/c.pem" -days 1 -subj /CN=fake 2>/dev/null
        python3 -I "$HERE/fake_cast.py" --port $PORT --cert "$DIR/c.pem" --key "$DIR/k.pem" --out "$DIR/cast.pcm" --seconds 3 --cipher $CIPHER > "$DIR/cast.log" 2>&1 &
        RX=$!
        i=0; while ! grep -q ready "$DIR/cast.log" 2>/dev/null; do i=$((i + 1)); [ $i -gt 50 ] && break; sleep 0.1; done
        BOINGCAST_STORE="$DIR/store" "$BIN" --auth cast --port $PORT 127.0.0.1 "$WAV" > "$DIR/cast.cli" 2>&1 || true
        wait $RX || true
        grep -qF "/stream.wav 'Gr\\xfc\\xdfe \"1\" \\\\ x'" "$DIR/cast.log" || { echo "cast: wrong title"; cat "$DIR/cast.log" "$DIR/cast.cli"; exit 1; }
        grep -q "cover [0-9]* image/png" "$DIR/cast.log" || { echo "cast: no cover"; cat "$DIR/cast.log" "$DIR/cast.cli"; exit 1; }
        grep -q "guess 404" "$DIR/cast.log" || { echo "cast: stream served without the token"; cat "$DIR/cast.log" "$DIR/cast.cli"; exit 1; }
        python3 -I - "$DIR/in.wav" "$DIR/cast.pcm" <<'PY' || { cat "$DIR/cast.log" "$DIR/cast.cli"; exit 1; }
import sys, wave
w = wave.open(sys.argv[1]); src = w.readframes(w.getnframes())
got = open(sys.argv[2], "rb").read()
i = next((k for k in range(0, len(got), 4) if got[k:k + 4] != bytes(4)), None)
assert i is not None and len(got) - i > 100000, "too little audio"
n = min(len(got) - i, len(src))
assert got[i:i + n] == src[:n], "PCM differs"
print("cast: ok (%d bytes, %d frames of leading silence)" % (n, i // 4))
PY
        [ "$m" = castaes ] && echo "castaes: ok (AES-128-GCM)"
        [ "$m" = castrsa ] && echo "castrsa: ok (RSA key exchange, AES-128-GCM)"
        continue
    fi
    # all the torture modes run against an AirPlay 2 transient receiver
    case $m in byname|lossy|slow|gone|asleep) RXMODE=transient ;; *) RXMODE=$m ;; esac
    GONE=""; [ "$m" = gone ] && GONE="--gone-after 2 --timeout 40"
    [ "$m" = asleep ] && GONE="--asleep-after 7 --timeout 40"
    python3 -I "$HERE/fake_receiver.py" --mode "$RXMODE" --port $PORT --out "$DIR/$m.pcm" $GONE > "$DIR/$m.log" 2>&1 &
    RX=$!
    i=0; while ! grep -q ready "$DIR/$m.log" 2>/dev/null; do i=$((i + 1)); [ $i -gt 50 ] && break; sleep 0.1; done
    if [ "$m" = byname ]; then
        # receiver found by name through a DNS-SD responder (direct query)
        python3 -I "$HERE/fake_mdns.py" --port 15353 --rx-port $PORT > "$DIR/mdns.log" 2>&1 &
        MD=$!
        i=0; while ! grep -q ready "$DIR/mdns.log" 2>/dev/null; do i=$((i + 1)); [ $i -gt 50 ] && break; sleep 0.1; done
        "$BIN" --list --mdns 127.0.0.1:15353 > "$DIR/list.txt" 2>&1 || true
        grep -q "TestBox .*127.0.0.1:$PORT .*AirPlay 2" "$DIR/list.txt" || { echo "list: TestBox not found"; cat "$DIR/list.txt"; kill $MD; exit 1; }
        echo "list: ok ($(tail -1 "$DIR/list.txt"))"
        BOINGCAST_STORE="$DIR/store" "$BIN" --mdns 127.0.0.1:15353 TestBox "$DIR/in.wav" > "$DIR/$m.cli" 2>&1 || true
        kill $MD 2>/dev/null || true
    elif [ "$m" = slow ]; then
        BOINGCAST_SLOW_AUDIO_US=12000 BOINGCAST_STORE="$DIR/store" "$BIN" --port $PORT 127.0.0.1 "$DIR/in.wav" > "$DIR/$m.cli" 2>&1 || true
    elif [ "$m" = gone ] || [ "$m" = asleep ]; then
        # the receiver stops answering 2 s into a 30 s file (an Apple TV gone to sleep;
        # asleep: timing requests stop after 7 s); the CLI must notice well before the end
        python3 -I "$HERE/make_wav.py" "$DIR/long.wav" "$DIR/long.pcm" 30
        T0=$(date +%s)
        BOINGCAST_STORE="$DIR/store" "$BIN" --port $PORT 127.0.0.1 "$DIR/long.wav" > "$DIR/$m.cli" 2>&1 || true
        T1=$(date +%s)
        kill $RX 2>/dev/null || true
    elif [ "$m" = lossy ]; then
        BOINGCAST_FAIL_AUDIO_EVERY=10 BOINGCAST_STORE="$DIR/store" "$BIN" --port $PORT 127.0.0.1 "$DIR/in.wav" > "$DIR/$m.cli" 2>&1 || true
    else
        if [ "$m" = ap1 ]; then ARGS="--airplay1"; else ARGS=""; fi
        BOINGCAST_STORE="$DIR/store" "$BIN" $ARGS --port $PORT 127.0.0.1 "$DIR/in.wav" > "$DIR/$m.cli" 2>&1 || true
    fi
    wait $RX || true
    # the verdicts: special modes check the CLI's words, the rest the PCM
    if [ "$m" = slow ]; then
        grep -q "too slow for the stream (Only [0-9]* of [0-9]* KB/s got through.)" "$DIR/$m.cli" || { echo "slow: no too-slow message"; cat "$DIR/$m.cli"; exit 1; }
        echo "slow: ok ($(grep -o 'about [0-9]* of [0-9]* KB/s' "$DIR/$m.cli"))"
        continue
    fi
    if [ "$m" = gone ] || [ "$m" = asleep ]; then
        grep -q "stopped answering" "$DIR/$m.cli" || { echo "$m: no 'stopped answering'"; cat "$DIR/$m.cli"; exit 1; }
        [ $((T1 - T0)) -lt 27 ] || { echo "$m: took $((T1 - T0)) s"; exit 1; }
        echo "$m: ok (ended after $((T1 - T0)) s)"
        continue
    fi
    if [ "$m" = lossy ]; then
        N=$(sed -n 's/.*warning: \([0-9]*\) packets could not be sent.*/\1/p' "$DIR/$m.cli")
        [ -n "$N" ] && [ "$N" -gt 0 ] || { echo "lossy: no failure count"; cat "$DIR/$m.cli"; exit 1; }
        echo "lossy: ok ($N packets reported as not sent)"
        continue
    fi
    python3 -I "$HERE/compare_pcm.py" "$DIR/in.pcm" "$DIR/$m.pcm" "$m" || { cat "$DIR/$m.log" "$DIR/$m.cli"; exit 1; }
done

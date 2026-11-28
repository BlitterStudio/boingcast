#!/usr/bin/env python3
"""fake_receiver.py - a fake AirPlay receiver for end-to-end tests over real
sockets. It talks RTSP, pairs, decrypts and keeps every sample it hears.

Modes:
  ap1        plain RAOP (OPTIONS, ANNOUNCE, SETUP, RECORD), L16 audio
  transient  AirPlay 2 with HAP transient pairing (PIN 3939), encrypted
             control and event channels, ChaCha20-Poly1305 ALAC audio

It writes the received PCM (16-bit stereo, big-endian samples converted to
little-endian) to --out when the sender sends TEARDOWN or closes, then exits.
Written for BoingCast's tests, after the fake receiver of
airplay2-sender-cpp's test suite. Needs pyca/cryptography (transient mode).
"""
import argparse, hashlib, os, plistlib, select, socket, struct, sys, time

N = int("FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E088A67CC74020BBEA63B139B22514A08798E3404DDEF9519B3CD3A431B302B0A6DF25F14374FE1356D6D51C245E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7EDEE386BFB5A899FA5AE9F24117C4B1FE649286651ECE45B3DC2007CB8A163BF0598DA48361C55D39A69163FA8FD24CF5F83655D23DCA3AD961C62F356208552BB9ED529077096966D670C354E4ABC9804F1746C08CA18217C32905E462E36CE3BE39E772C180E86039B2783A2EC07A28FB5C55DF06F4C52C9DE2BCBF6955817183995497CEA956AE515D2261898FA051015728E5A8AAAC42DAD33170D04507A33A85521ABDF1CBA64ECFB850458DBEF0A8AEA71575D060C7DB3970F85A6E1E4C7ABF5AE8CDB0933D71E8C94E04A25619DCEE3D2261AD2EE6BF12FFA06D98A0864D87602733EC86A64521F2B18177B200CBBE117577A615D6C770988C0BAD946E208E24FA074E5AB3143DB5BFCE0FD108E4B82D120A93AD2CAFFFFFFFFFFFFFFFF", 16)
G = 5
H = lambda b: hashlib.sha512(b).digest()
nat = lambda x: x.to_bytes((x.bit_length() + 7) // 8, "big")
pad = lambda x: x.to_bytes(384, "big")


# HAP TLV8: type, length, up to 255 bytes; a repeated type continues the
# previous item (fragments are glued back together)
def tlv_decode(b):
    out, i, prev = {}, 0, None
    while i + 2 <= len(b):
        t, l = b[i], b[i + 1]
        v = b[i + 2:i + 2 + l]
        if t == prev and t in out:
            out[t] += v
        else:
            out.setdefault(t, v)
        prev = t
        i += 2 + l
    return out


# the other direction: long values are cut into 255-byte fragments
def tlv_encode(items):
    out = b""
    for t, v in items:
        pos = 0
        while True:
            chunk = v[pos:pos + 255]
            out += bytes([t, len(chunk)]) + chunk
            pos += 255
            if pos >= len(v):
                break
    return out


# HKDF-SHA512, the key mill of HAP
def hkdf(salt, info, ikm, n=32):
    from cryptography.hazmat.primitives.kdf.hkdf import HKDF
    from cryptography.hazmat.primitives import hashes
    return HKDF(hashes.SHA512(), n, salt.encode(), info.encode()).derive(ikm)


def aead(key):
    from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
    return ChaCha20Poly1305(key)


# 96-bit nonce: 4 zero bytes and the 64-bit little-endian message counter
def ctr_nonce(n):
    return b"\0\0\0\0" + struct.pack("<Q", n)


class Channel:
    """Encrypted framing: [2-byte LE len][cipher][tag], AAD = the length."""
    def __init__(self, rx_key, tx_key):
        self.rx, self.tx, self.rc, self.tc, self.buf = aead(rx_key), aead(tx_key), 0, 0, b""

    def feed(self, data):
        self.buf += data
        out = b""
        while len(self.buf) >= 2:
            n = self.buf[0] | (self.buf[1] << 8)
            if len(self.buf) < 2 + n + 16:
                break
            out += self.rx.decrypt(ctr_nonce(self.rc), self.buf[2:2 + n + 16], self.buf[:2])
            self.rc += 1
            self.buf = self.buf[2 + n + 16:]
        return out

    def seal(self, data):
        out = b""
        for i in range(0, len(data), 1024):
            chunk = data[i:i + 1024]
            lp = struct.pack("<H", len(chunk))
            out += lp + self.tx.encrypt(ctr_nonce(self.tc), chunk, lp)
            self.tc += 1
        return out


# cut complete RTSP/HTTP requests (head plus Content-Length body) off the
# buffer; whatever is left over waits for the next recv
def parse_requests(buf):
    reqs = []
    while b"\r\n\r\n" in buf:
        head, rest = buf.split(b"\r\n\r\n", 1)
        lines = head.decode("latin-1").split("\r\n")
        hdr = {}
        for l in lines[1:]:
            if ":" in l:
                k, v = l.split(":", 1)
                hdr[k.strip().lower()] = v.strip()
        n = int(hdr.get("content-length", "0"))
        if len(rest) < n:
            break
        method, uri, ver = (lines[0].split(" ") + ["", "", ""])[:3]
        reqs.append((method, uri, ver, hdr, rest[:n]))
        buf = rest[n:]
    return reqs, buf


# a response echoing the CSeq; HTTP requests get an HTTP status line, the rest RTSP/1.0
def reply(ver, hdr, code=200, text="OK", extra="", body=b""):
    r = "%s %d %s\r\nCSeq: %s\r\n" % (ver if ver.startswith("HTTP") else "RTSP/1.0", code, text, hdr.get("cseq", "0"))
    r += extra
    if body:
        r += "Content-Length: %d\r\n" % len(body)
    return (r + "\r\n").encode() + body


def alac_uncompressed_decode(b):
    """352 stereo frames after the 23-bit header (see bc_alac.c), read as raw
    16-bit big-endian samples: no entropy coding to undo here."""
    bits = int.from_bytes(b, "big")
    total = len(b) * 8
    samples = []
    pos = total - 23
    for _ in range(352 * 2):
        pos -= 16
        samples.append((bits >> pos) & 0xFFFF)
    return samples


# one sender, one session: the select() loop that plays receiver
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", default="transient", choices=["ap1", "transient"])
    ap.add_argument("--port", type=int, default=7000)
    ap.add_argument("--out", required=True)
    ap.add_argument("--timeout", type=float, default=60)
    ap.add_argument("--gone-after", type=float, default=0,
                    help="seconds after RECORD from which no request is answered (a receiver gone to sleep)")
    ap.add_argument("--asleep-after", type=float, default=0,
                    help="seconds after RECORD from which timing requests stop, but requests are still "
                         "answered (an Apple TV switched off with its remote)")
    a = ap.parse_args()

    lsock = socket.socket()
    lsock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    lsock.bind(("0.0.0.0", a.port))
    lsock.listen(1)
    audio = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); audio.bind(("0.0.0.0", 0))
    control = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); control.bind(("0.0.0.0", 0))
    events = socket.socket(); events.bind(("0.0.0.0", 0)); events.listen(1)
    print("ready", flush=True)

    conn, _ = lsock.accept()
    deadline = time.time() + a.timeout
    plain = b""
    chan = None
    srp = {}
    audio_key = None
    pcm = {}
    first_seq = None
    ev_conn = None
    done = False
    stats = {"audio": 0, "sync": 0}
    record_at = None
    timing_to = None                    # the sender's timing port (from SETUP)
    next_timing = 0
    timing = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); timing.bind(("0.0.0.0", 0))

    def send(data):
        conn.sendall(chan.seal(data) if chan else data)

    while not done and time.time() < deadline:
        socks = [conn, audio, control, events] + ([ev_conn] if ev_conn else [])
        r, _, _ = select.select(socks, [], [], 0.2)
        # an awake receiver asks for the time every 3 s (NTP over UDP)
        if timing_to and time.time() >= next_timing and not (
                a.asleep_after and record_at and time.time() > record_at + a.asleep_after):
            timing.sendto(bytes([0x80, 0xD2, 0, 7]) + bytes(28), ("127.0.0.1", timing_to))
            next_timing = time.time() + 3
        for s in r:
            if s is events:
                ev_conn, _ = events.accept()
            elif s is ev_conn:
                if not ev_conn.recv(4096):
                    ev_conn = None
            elif s is control:
                control.recv(2048)
                stats["sync"] += 1
            elif s is audio:
                pkt = audio.recv(4096)
                stats["audio"] += 1
                seq = struct.unpack(">H", pkt[2:4])[0]
                if a.mode == "ap1":
                    payload = pkt[12:]
                    samples = list(struct.unpack(">%dH" % (len(payload) // 2), payload))
                else:
                    nonce = b"\0\0\0\0" + pkt[-8:]
                    pt = aead(audio_key).decrypt(nonce, pkt[12:-8], pkt[4:12])
                    samples = alac_uncompressed_decode(pt)
                if first_seq is None:
                    first_seq = seq
                pcm[(seq - first_seq) & 0xFFFF] = samples
            elif s is conn:
                data = conn.recv(65536)
                if not data:
                    done = True
                    break
                plain += chan.feed(data) if chan else data
                reqs, plain = parse_requests(plain)
                for method, uri, ver, hdr, body in reqs:
                    if method == "RECORD" and record_at is None:
                        record_at = time.time()
                    if a.gone_after and record_at and time.time() > record_at + a.gone_after:
                        continue                # asleep: no answers any more
                    # transient pair-setup: SRP-6a (3072-bit group, SHA-512)
                    # with the fixed PIN 3939, M1 then M3, no long-term keys
                    if method == "POST" and uri == "/pair-setup":
                        t = tlv_decode(body)
                        st = t.get(6, b"\0")[0]
                        if st == 1:
                            srp["salt"] = os.urandom(16)
                            x = int.from_bytes(H(srp["salt"] + H(b"Pair-Setup:3939")), "big")
                            srp["v"] = pow(G, x, N)
                            srp["b"] = int.from_bytes(os.urandom(32), "big")
                            k = int.from_bytes(H(pad(N) + pad(G)), "big")
                            srp["B"] = (k * srp["v"] + pow(G, srp["b"], N)) % N
                            send(reply(ver, hdr, body=tlv_encode([(6, b"\x02"), (2, srp["salt"]), (3, nat(srp["B"]))])))
                        elif st == 3:
                            A = int.from_bytes(t[3], "big")
                            u = int.from_bytes(H(pad(A) + pad(srp["B"])), "big")
                            S = pow(A * pow(srp["v"], u, N), srp["b"], N)
                            K = H(nat(S))
                            hx = bytes(p ^ q for p, q in zip(H(nat(N)), H(nat(G))))
                            m1 = H(hx + H(b"Pair-Setup") + srp["salt"] + nat(A) + nat(srp["B"]) + K)
                            if m1 != t[4]:
                                send(reply(ver, hdr, body=tlv_encode([(6, b"\x04"), (7, b"\x02")])))
                                continue
                            m2 = H(nat(A) + m1 + K)
                            send(reply(ver, hdr, body=tlv_encode([(6, b"\x04"), (4, m2)])))
                            # the sender writes with Control-Write; we read with it
                            chan = Channel(hkdf("Control-Salt", "Control-Write-Encryption-Key", K),
                                           hkdf("Control-Salt", "Control-Read-Encryption-Key", K))
                            audio_key = K[:32]
                    elif method == "GET" and uri == "/info":
                        send(reply(ver, hdr, extra="Content-Type: application/x-apple-binary-plist\r\n",
                                   body=plistlib.dumps({"name": "fake"}, fmt=plistlib.FMT_BINARY)))
                    elif method == "SETUP" and a.mode == "transient":
                        pl = plistlib.loads(body) if body else {}
                        if pl.get("timingPort"):
                            timing_to = pl["timingPort"]
                        if "streams" in pl:
                            out = {"streams": [{"dataPort": audio.getsockname()[1],
                                                "controlPort": control.getsockname()[1], "type": 96}]}
                        else:
                            out = {"eventPort": events.getsockname()[1], "timingPort": 0}
                        send(reply(ver, hdr, extra="Content-Type: application/x-apple-binary-plist\r\n",
                                   body=plistlib.dumps(out, fmt=plistlib.FMT_BINARY)))
                    elif method == "SETUP":
                        tr = "RTP/AVP/UDP;unicast;mode=record;server_port=%d;control_port=%d;timing_port=%d" % (
                            audio.getsockname()[1], control.getsockname()[1], control.getsockname()[1])
                        send(reply(ver, hdr, extra="Transport: %s\r\nSession: 1\r\n" % tr))
                    elif method == "TEARDOWN":
                        send(reply(ver, hdr))
                        done = True
                    else:   # OPTIONS, ANNOUNCE, RECORD, SET_PARAMETER, POST /feedback
                        send(reply(ver, hdr))
    # stitch the packets back together in sequence order and dump the PCM
    out = []
    for i in sorted(pcm):
        out += pcm[i]
    with open(a.out, "wb") as f:
        f.write(struct.pack("<%dH" % len(out), *out))
    print("packets %d sync %d frames %d" % (stats["audio"], stats["sync"], len(out) // 2), flush=True)


if __name__ == "__main__":
    main()

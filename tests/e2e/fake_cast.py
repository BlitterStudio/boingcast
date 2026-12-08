#!/usr/bin/env python3
"""fake_cast.py - a Chromecast impostor for the end-to-end test.

TLS 1.2 on a port (self-signed certificate made by openssl), CASTV2 framing,
LAUNCH of the Default Media Receiver, LOAD; then it fetches the stream URL the
sender gave and the cover picture, and records the PCM it gets, byte by byte.
  fake_cast.py --port P --cert C --key K --out out.pcm [--seconds S] [--silent-after S]"""
import argparse, json, select, socket, ssl, struct, threading, time, urllib.error, urllib.request


# protobuf base-128 varint: 7 bits per byte, top bit says "more to come"
def varint(v):
    out = b""
    while v >= 0x80:
        out += bytes([(v & 0x7F) | 0x80]); v >>= 7
    return out + bytes([v])


# one CASTV2 CastMessage, hand-rolled protobuf: protocol_version 0, source,
# destination, namespace, payload_type 0 (string), JSON payload; then the
# 4-byte big-endian length in front
def msg(src, dst, ns, payload):
    def s(f, b):
        return varint(f << 3 | 2) + varint(len(b)) + b
    m = b"\x08\x00" + s(2, src.encode()) + s(3, dst.encode()) + s(4, ns.encode()) + b"\x28\x00" + \
        s(6, json.dumps(payload).encode())
    return struct.pack(">I", len(m)) + m


# the reverse trip: walk the protobuf fields (varints skipped, length-delimited
# kept) and hand back source, destination, namespace and the decoded JSON
def parse(m):
    off, out = 0, {}
    while off < len(m):
        tag = 0; sh = 0
        while True:
            b = m[off]; off += 1; tag |= (b & 0x7F) << sh; sh += 7
            if not b & 0x80: break
        if tag & 7 == 0:
            while m[off] & 0x80: off += 1
            off += 1
        else:
            ln = 0; sh = 0
            while True:
                b = m[off]; off += 1; ln |= (b & 0x7F) << sh; sh += 7
                if not b & 0x80: break
            out[tag >> 3] = m[off:off + ln]; off += ln
    return out[2].decode(), out[3].decode(), out[4].decode(), json.loads(out[6].decode())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, required=True)
    ap.add_argument("--cert", required=True)
    ap.add_argument("--key", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--seconds", type=float, default=6, help="how long to record the stream")
    ap.add_argument("--silent-after", type=float, default=0, help="stop answering after S s of streaming")
    ap.add_argument("--cipher", default="ECDHE-RSA-CHACHA20-POLY1305", help="the one TLS suite offered")
    a = ap.parse_args()
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    ctx.set_ciphers(a.cipher)
    ctx.load_cert_chain(a.cert, a.key)
    ls = socket.socket(); ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    ls.bind(("127.0.0.1", a.port)); ls.listen(1)
    print("ready", flush=True)
    raw, _ = ls.accept()
    c = ctx.wrap_socket(raw, server_side=True)
    buf = b""
    pcm = bytearray()
    cover = {}
    started = None
    pings = 0

    # the media side, in its own thread: grab the cover, then pull the WAV
    # stream for --seconds and keep the PCM behind the 44-byte header
    def fetch(url, base):
        # without the session's token in the path the server answers 404
        host = url.split("/")[2]
        try:
            urllib.request.urlopen("http://%s/stream.wav" % host, timeout=5)
            cover["guess"] = "served"
        except urllib.error.HTTPError as e:
            cover["guess"] = e.code
        r = urllib.request.urlopen(url.replace("stream.wav", "cover.png"), timeout=5)
        cover["len"] = len(r.read()); cover["type"] = r.headers.get("Content-Type")
        s = urllib.request.urlopen(url, timeout=5)
        hdr = s.read(44)
        assert hdr[:4] == b"RIFF" and hdr[8:12] == b"WAVE", hdr
        end = time.time() + a.seconds
        while time.time() < end:
            d = s.read(4096)
            if not d: break
            pcm.extend(d)
        s.close()

    # the main loop: unframe CASTV2 messages and answer them, until the
    # recording has run its course (plus 2 s of grace)
    t = None
    while True:
        if started and time.time() > started + a.seconds + 2:
            break
        r, _, _ = select.select([c], [], [], 0.2)
        if not r:
            continue
        d = c.recv(65536)
        if not d:
            break
        buf += d
        while len(buf) >= 4 and len(buf) >= 4 + struct.unpack(">I", buf[:4])[0]:
            n = struct.unpack(">I", buf[:4])[0]
            src, dst, ns, p = parse(buf[4:4 + n]); buf = buf[4 + n:]
            silent = a.silent_after and started and time.time() > started + a.silent_after
            if silent:
                continue
            typ = p.get("type")
            if typ == "PING":
                pings += 1
                c.sendall(msg(dst, src, ns, {"type": "PONG"}))
            elif typ == "LAUNCH":
                c.sendall(msg("receiver-0", src, "urn:x-cast:com.google.cast.receiver", {
                    "type": "RECEIVER_STATUS", "requestId": p["requestId"], "status": {"applications": [{
                        "appId": "CC1AD845", "displayName": "Default Media Receiver",
                        "sessionId": "sess-1", "transportId": "transport-1"}]}}))
            elif typ == "LOAD":
                url = p["media"]["contentId"]
                print("load", url, ascii(p["media"]["metadata"]["title"]), flush=True)
                c.sendall(msg("transport-1", src, "urn:x-cast:com.google.cast.media", {
                    "type": "MEDIA_STATUS", "status": [{"playerState": "BUFFERING"}]}))
                started = time.time()
                t = threading.Thread(target=fetch, args=(url, None)); t.start()
            elif typ == "STOP":
                print("stop", flush=True)
    if t: t.join()
    with open(a.out, "wb") as f:
        f.write(pcm)
    print("bytes %d cover %s %s pings %d guess %s" % (len(pcm), cover.get("len"), cover.get("type"), pings, cover.get("guess")), flush=True)


if __name__ == "__main__":
    main()

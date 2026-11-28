#!/usr/bin/env python3
"""fake_mdns.py - a pocket-sized DNS-SD responder for the tests.

Answers any query on --port by unicast with PTR, SRV, TXT and A records for
one AirPlay 2 receiver ("TestBox" at 127.0.0.1:--rx-port, transient pairing
flags). No multicast, no probing, no conflicts: just the answers."""
import argparse, socket, struct, time


# a DNS name in wire format: length-prefixed labels, zero byte at the end
def name(n):
    out = b""
    for l in n.split("."):
        out += bytes([len(l)]) + l.encode()
    return out + b"\0"


# one resource record, class IN with the cache-flush bit (0x8001)
def rr(owner, typ, rdata, ttl=120):
    return name(owner) + struct.pack(">HHIH", typ, 0x8001, ttl, len(rdata)) + rdata


# TXT rdata: each string with its length byte in front
def txt(items):
    return b"".join(bytes([len(i)]) + i.encode() for i in items)


ap = argparse.ArgumentParser()
ap.add_argument("--port", type=int, default=15353)
ap.add_argument("--rx-port", type=int, default=7000)
ap.add_argument("--seconds", type=float, default=30)
ap.add_argument("--bind", default="127.0.0.1")
ap.add_argument("--host-ip", default="127.0.0.1")
a = ap.parse_args()

s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind((a.bind, a.port))
s.settimeout(0.2)
inst = "TestBox._airplay._tcp.local"
raop = "AABBCCDDEEFF@TestBox._raop._tcp.local"
host = "testbox.local"
answers = [
    rr("_airplay._tcp.local", 12, name(inst)),
    rr(inst, 33, struct.pack(">HHH", 0, 0, a.rx_port) + name(host)),
    rr(inst, 16, txt(["deviceid=AA:BB:CC:DD:EE:FF", "features=0x4A7FCA00,0xBC354BD0", "flags=0x4", "model=AudioAccessory5,1"])),
    rr("_raop._tcp.local", 12, name(raop)),
    rr(raop, 33, struct.pack(">HHH", 0, 0, a.rx_port) + name(host)),
    rr(raop, 16, txt(["am=AudioAccessory5,1", "ft=0x4A7FCA00,0xBC354BD0", "sf=0x4", "et=0,3,5"])),
    rr(host, 1, socket.inet_aton(a.host_ip)),
]
print("ready", flush=True)
end = time.time() + a.seconds
while time.time() < end:
    try:
        q, src = s.recvfrom(2048)
    except socket.timeout:
        continue
    # shorter than a DNS header, or a response (QR bit): not for us
    if len(q) < 12 or q[2] & 0x80:
        continue
    resp = q[:2] + struct.pack(">HHHHH", 0x8400, 0, len(answers), 0, 0) + b"".join(answers)
    s.sendto(resp, src)

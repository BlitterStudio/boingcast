# tools/gen_rsa_vectors.py SCRATCH > tests/vectors_rsa.h; SCRATCH holds k.pem (RSA key),
# c.der (its certificate) and ec.der (a P-256 certificate), made with openssl.
# Writes certificates, public-operation and PKCS#1 known answers.
import hashlib, random, subprocess, sys
S = sys.argv[1]
def der_int_fields(path):
    t = subprocess.run(['openssl','rsa','-in',path,'-text','-noout'],capture_output=True,text=True).stdout
    def grab(name):
        i = t.index(name+':'); j = i+len(name)+1; out=''
        for line in t[j:].splitlines()[1:]:
            if not line.startswith('    '): break
            out += line.strip().replace(':','')
        return int(out,16)
    e = int(t.split('publicExponent: ')[1].split()[0])
    return grab('modulus'), e, grab('privateExponent')
n, e, d = der_int_fields(S+'/k.pem')
cert = open(S+'/c.der','rb').read(); ec = open(S+'/ec.der','rb').read()
rnd = random.Random(1209)
def odd(bits):
    x = rnd.getrandbits(bits) | (1 << (bits-1)) | 1
    return x
def hx(b): return b.hex()
def be(x, l): return x.to_bytes(l,'big')
cases = []
for bits, ee in ((1024, 3), (2048, 65537), (3072, 65537), (1032, 17)):
    m = odd(bits); l = (bits+7)//8
    b = rnd.getrandbits(bits) % m
    cases.append((hx(be(m,l)), ee, hx(be(b,l)), hx(be(pow(b,ee,m),l))))
# PKCS#1 v1.5 with the seed expansion of bc_rsa.c
seed = bytes(range(32)); msg = bytes([3,3]) + bytes(range(100,146))
l = (n.bit_length()+7)//8; ps = l-3-len(msg); out=b''; ctr=0
while len(out) < ps:
    h = hashlib.sha256(seed + ctr.to_bytes(4,'big')).digest(); ctr += 1
    out += bytes(x for x in h if x)
em = b'\0\2' + out[:ps] + b'\0' + msg
c = pow(int.from_bytes(em,'big'), e, n)
assert pow(c, d, n).to_bytes(l,'big') == em
w = sys.stdout.write
w('/* vectors_rsa.h - made by tools/gen_rsa_vectors.py: certificates from openssl,\n * known answers from Python pow(). */\n')
w('static const char rsa_cert[] = "%s";\n' % hx(cert))
w('static const char rsa_cert_n[] = "%s";\n' % hx(be(n,l)))
w('static const unsigned long rsa_cert_e = %dUL;\n' % e)
w('static const char rsa_ec_cert[] = "%s";\n' % hx(ec))
w('static const char rsa_pkcs_seed[] = "%s";\nstatic const char rsa_pkcs_msg[] = "%s";\nstatic const char rsa_pkcs_out[] = "%s";\n' % (hx(seed), hx(msg), hx(be(c,l))))
w('static const struct { const char *n; unsigned long e; const char *base, *out; } rsa_kat[] = {\n')
for cs in cases: w('    { "%s",\n      %dUL,\n      "%s",\n      "%s" },\n' % cs)
w('};\n')

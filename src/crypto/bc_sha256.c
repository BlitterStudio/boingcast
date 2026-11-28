/* bc_sha256.c - SHA-256 (FIPS 180-4), HMAC-SHA256 (RFC 2104) and the
 * TLS 1.2 PRF (RFC 5246 5), for the Google Cast channel. 32-bit words only.
 *
 * SHA-256 is the 68k's favourite hash: native 32-bit words, no 64-bit
 * library calls, just rotates and adds all the way down. */
#include <string.h>
#include "bc_sha256.h"
#include "bc_crypto_ref.h"

/* the 64 round constants (cube roots of the first 64 primes) */
static const uint32_t K[64] = {
    0x428a2f98UL,0x71374491UL,0xb5c0fbcfUL,0xe9b5dba5UL,0x3956c25bUL,0x59f111f1UL,0x923f82a4UL,0xab1c5ed5UL,
    0xd807aa98UL,0x12835b01UL,0x243185beUL,0x550c7dc3UL,0x72be5d74UL,0x80deb1feUL,0x9bdc06a7UL,0xc19bf174UL,
    0xe49b69c1UL,0xefbe4786UL,0x0fc19dc6UL,0x240ca1ccUL,0x2de92c6fUL,0x4a7484aaUL,0x5cb0a9dcUL,0x76f988daUL,
    0x983e5152UL,0xa831c66dUL,0xb00327c8UL,0xbf597fc7UL,0xc6e00bf3UL,0xd5a79147UL,0x06ca6351UL,0x14292967UL,
    0x27b70a85UL,0x2e1b2138UL,0x4d2c6dfcUL,0x53380d13UL,0x650a7354UL,0x766a0abbUL,0x81c2c92eUL,0x92722c85UL,
    0xa2bfe8a1UL,0xa81a664bUL,0xc24b8b70UL,0xc76c51a3UL,0xd192e819UL,0xd6990624UL,0xf40e3585UL,0x106aa070UL,
    0x19a4c116UL,0x1e376c08UL,0x2748774cUL,0x34b0bcb5UL,0x391c0cb3UL,0x4ed8aa4aUL,0x5b9cca4fUL,0x682e6ff3UL,
    0x748f82eeUL,0x78a5636fUL,0x84c87814UL,0x8cc70208UL,0x90befffaUL,0xa4506cebUL,0xbef9a3f7UL,0xc67178f2UL
};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

/* one 64-byte block: expand the schedule to 64 words, run 64 rounds */
static void compress(uint32_t st[8], const uint8_t *p)
{
    uint32_t w[64], a, b, c, d, e, f, g, h;
    int i;
    for (i = 0; i < 16; i++) w[i] = bc_get_be32(p + 4 * i);
    for (i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = st[0]; b = st[1]; c = st[2]; d = st[3]; e = st[4]; f = st[5]; g = st[6]; h = st[7];
    for (i = 0; i < 64; i++) {
        uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    st[0] += a; st[1] += b; st[2] += c; st[3] += d; st[4] += e; st[5] += f; st[6] += g; st[7] += h;
}

void bc_sha256_init(bc_sha256_ctx *c)
{
    static const uint32_t iv[8] = { 0x6a09e667UL, 0xbb67ae85UL, 0x3c6ef372UL, 0xa54ff53aUL,
                                    0x510e527fUL, 0x9b05688cUL, 0x1f83d9abUL, 0x5be0cd19UL };
    memcpy(c->st, iv, sizeof iv);
    c->len = 0;
    c->used = 0;
}

/* buffer up to 64 bytes, compress each full block */
void bc_sha256_update(bc_sha256_ctx *c, const uint8_t *m, size_t len)
{
    c->len += (uint32_t)len;
    while (len) {
        size_t take = 64 - c->used;
        if (take > len) take = len;
        memcpy(c->buf + c->used, m, take);
        c->used += take;
        m += take;
        len -= take;
        if (c->used == 64) { compress(c->st, c->buf); c->used = 0; }
    }
}

/* 0x80, zero pad to 56, the 64-bit big-endian bit length, last compress */
void bc_sha256_final(bc_sha256_ctx *c, uint8_t out[32])
{
    uint32_t bits_hi = c->len >> 29, bits_lo = c->len << 3;
    int i;
    c->buf[c->used++] = 0x80;
    if (c->used > 56) {
        memset(c->buf + c->used, 0, 64 - c->used);
        compress(c->st, c->buf);
        c->used = 0;
    }
    memset(c->buf + c->used, 0, 56 - c->used);
    bc_put_be32(c->buf + 56, bits_hi);
    bc_put_be32(c->buf + 60, bits_lo);
    compress(c->st, c->buf);
    for (i = 0; i < 8; i++) bc_put_be32(out + 4 * i, c->st[i]);
}

void bc_sha256(const uint8_t *m, size_t len, uint8_t out[32])
{
    bc_sha256_ctx c;
    bc_sha256_init(&c);
    bc_sha256_update(&c, m, len);
    bc_sha256_final(&c, out);
}

/* HMAC over the concatenation of up to three parts: the PRF glues label
 * and seed without a copy */
static void hmac3(const uint8_t *key, size_t key_len, const uint8_t *a, size_t al,
                  const uint8_t *b, size_t bl, const uint8_t *d, size_t dl, uint8_t out[32])
{
    uint8_t k[64], pad[64];
    bc_sha256_ctx c;
    int i;
    memset(k, 0, sizeof k);
    if (key_len > 64) bc_sha256(key, key_len, k);
    else memcpy(k, key, key_len);
    for (i = 0; i < 64; i++) pad[i] = (uint8_t)(k[i] ^ 0x36);
    bc_sha256_init(&c);
    bc_sha256_update(&c, pad, 64);
    if (al) bc_sha256_update(&c, a, al);
    if (bl) bc_sha256_update(&c, b, bl);
    if (dl) bc_sha256_update(&c, d, dl);
    bc_sha256_final(&c, out);
    for (i = 0; i < 64; i++) pad[i] = (uint8_t)(k[i] ^ 0x5c);
    bc_sha256_init(&c);
    bc_sha256_update(&c, pad, 64);
    bc_sha256_update(&c, out, 32);
    bc_sha256_final(&c, out);
    bc_wipe(k, sizeof k);                  /* no key material left on the stack */
    bc_wipe(pad, sizeof pad);
    bc_wipe(&c, sizeof c);
}

void bc_hmac_sha256(const uint8_t *key, size_t key_len, const uint8_t *m, size_t len, uint8_t out[32])
{
    hmac3(key, key_len, m, len, NULL, 0, NULL, 0, out);
}

/* P_SHA256: A(0) = label | seed, A(i) = HMAC(secret, A(i-1)), output
 * blocks HMAC(secret, A(i) | label | seed) until out_len is filled */
void bc_tls_prf(const uint8_t *secret, size_t slen, const char *label,
                const uint8_t *seed, size_t seed_len, uint8_t *out, size_t out_len)
{
    uint8_t a[32], blk[32];
    size_t ll = strlen(label);
    hmac3(secret, slen, (const uint8_t *)label, ll, seed, seed_len, NULL, 0, a);     /* A(1) */
    while (out_len) {
        size_t take = out_len < 32 ? out_len : 32;
        hmac3(secret, slen, a, 32, (const uint8_t *)label, ll, seed, seed_len, blk);
        memcpy(out, blk, take);
        out += take;
        out_len -= take;
        hmac3(secret, slen, a, 32, NULL, 0, NULL, 0, a);                            /* A(i+1) */
    }
    bc_wipe(a, sizeof a);
    bc_wipe(blk, sizeof blk);
}

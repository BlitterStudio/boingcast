/* bc_rsa.c - RSA public key from a certificate, PKCS#1 v1.5 encryption.
 * RFC 5280 4.1 (certificate layout), RFC 8017 7.2.1 (RSAES-PKCS1-v1_5),
 * RFC 5246 7.4.7.1 (the premaster secret it carries). See bc_rsa.h. */
#include <string.h>
#include "bc_rsa.h"
#include "bc_bignum.h"
#include "bc_sha256.h"
#include "bc_crypto_ref.h"

#define RSA_W (BC_RSA_MAX / 4)

/* One DER header at *p: the tag must be tag (any when tag < 0), the
 * length in short or long form (at most three bytes). *p moves to the
 * contents, *len is their length, both checked against end. */
static int der(const uint8_t **p, const uint8_t *end, int tag, size_t *len)
{
    const uint8_t *q = *p;
    size_t l;
    if (end - q < 2 || (tag >= 0 && *q != tag)) return -1;
    q++;
    l = *q++;
    if (l & 0x80) {
        int nb = (int)(l & 0x7f);
        if (nb < 1 || nb > 3 || end - q < nb) return -1;
        for (l = 0; nb--; ) l = l << 8 | *q++;
    }
    if ((size_t)(end - q) < l) return -1;
    *p = q;
    *len = l;
    return 0;
}

/* step over one whole element */
static int skip(const uint8_t **p, const uint8_t *end)
{
    size_t l;
    if (der(p, end, -1, &l)) return -1;
    *p += l;
    return 0;
}

/* Certificate -> tbsCertificate -> [0] version, serial, signature,
 * issuer, validity, subject, subjectPublicKeyInfo { rsaEncryption,
 * BIT STRING { SEQUENCE { n, e } } } */
int bc_rsa_from_cert(bc_rsa_pub *k, const uint8_t *cert, size_t len)
{
    static const uint8_t rsa_oid[11] = { 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01 };
    const uint8_t *p = cert, *end = cert + len, *a;
    size_t l;
    int i;
    uint32_t e = 0;
    memset(k, 0, sizeof *k);
    if (der(&p, end, 0x30, &l)) return -1;          /* Certificate */
    end = p + l;
    if (der(&p, end, 0x30, &l)) return -1;          /* tbsCertificate */
    end = p + l;
    if (p < end && *p == 0xa0 && skip(&p, end)) return -1;
    for (i = 0; i < 5; i++)                         /* serial .. subject */
        if (skip(&p, end)) return -1;
    if (der(&p, end, 0x30, &l)) return -1;          /* subjectPublicKeyInfo */
    end = p + l;
    if (der(&p, end, 0x30, &l)) return -1;          /* AlgorithmIdentifier */
    a = p;
    p += l;
    if (l < sizeof rsa_oid || memcmp(a, rsa_oid, sizeof rsa_oid)) return -1;
    if (der(&p, end, 0x03, &l) || l < 1 || *p != 0) return -1;
    end = p + l;
    p++;
    if (der(&p, end, 0x30, &l)) return -1;          /* RSAPublicKey */
    end = p + l;
    if (der(&p, end, 0x02, &l)) return -1;          /* modulus */
    while (l && *p == 0) { p++; l--; }
    if (l < BC_RSA_MIN || l > BC_RSA_MAX || !(p[l - 1] & 1)) return -1;
    memcpy(k->n, p, l);
    k->nlen = l;
    p += l;
    if (der(&p, end, 0x02, &l)) return -1;          /* publicExponent */
    while (l && *p == 0) { p++; l--; }
    if (l < 1 || l > 4) return -1;
    while (l--) e = e << 8 | *p++;
    if (e < 3 || !(e & 1)) return -1;
    k->e = e;
    return 0;
}

/* x <<= 1 over nw words; returns the bit shifted out */
static uint32_t shl1(uint32_t *x, size_t nw)
{
    uint32_t c = 0;
    size_t i;
    for (i = 0; i < nw; i++) {
        uint32_t t = x[i] >> 31;
        x[i] = x[i] << 1 | c;
        c = t;
    }
    return c;
}

/* Square and multiply in Montgomery form. R^2 mod n by doubling (no
 * division needed), m0inv = -n^-1 mod 2^32 by Newton's iteration. A public
 * exponent of 65537 takes 17 squarings and two products. */
void bc_rsa_public(const bc_kernels *kern, const bc_rsa_pub *k, uint8_t *out, const uint8_t *base)
{
    uint32_t m[RSA_W], r2[RSA_W], b[RSA_W], acc[RSA_W], one[RSA_W];
    uint8_t tmp[BC_RSA_MAX];
    size_t nw = (k->nlen + 3) / 4, i;
    uint32_t inv, m0inv;
    int bit, started = 0;
    bc_bn_from_be(m, nw, k->n, k->nlen);
    inv = m[0];                                     /* right to 3 bits; each step doubles them */
    for (i = 0; i < 4; i++)
        inv *= 2 - m[0] * inv;
    m0inv = 0 - inv;
    memset(r2, 0, sizeof r2);
    r2[0] = 1;
    for (i = 0; i < 64 * nw; i++)                   /* 2^(64 nw) mod n */
        if (shl1(r2, nw) || bc_bn_cmp(r2, m, nw) >= 0)
            bc_bn_sub(r2, m, nw);
    memset(one, 0, sizeof one);
    one[0] = 1;
    bc_bn_from_be(b, nw, base, k->nlen);
    kern->mont_mul(b, b, r2, m, m0inv, nw);         /* base * R */
    kern->mont_mul(acc, one, r2, m, m0inv, nw);     /* 1 * R */
    for (bit = 31; bit >= 0; bit--) {
        if (started) kern->mont_mul(acc, acc, acc, m, m0inv, nw);
        if (k->e >> bit & 1) {
            kern->mont_mul(acc, acc, b, m, m0inv, nw);
            started = 1;
        }
    }
    kern->mont_mul(acc, acc, one, m, m0inv, nw);    /* out of Montgomery form */
    bc_bn_to_be(tmp, acc, nw);
    memcpy(out, tmp + 4 * nw - k->nlen, k->nlen);
    bc_wipe(b, sizeof b);
    bc_wipe(acc, sizeof acc);
    bc_wipe(tmp, sizeof tmp);
}

/* EM = 00 02 PS 00 msg, PS at least eight non-zero bytes taken from
 * SHA-256(seed | counter); then EM^e mod n */
int bc_rsa_encrypt(const bc_kernels *kern, const bc_rsa_pub *k, uint8_t *out,
                   const uint8_t *msg, size_t len, const uint8_t seed[32])
{
    uint8_t em[BC_RSA_MAX], blk[36], h[32];
    size_t ps, i = 2, j = 32;
    uint32_t ctr = 0;
    if (k->nlen < BC_RSA_MIN || len + 11 > k->nlen) return -1;
    ps = k->nlen - 3 - len;
    em[0] = 0;
    em[1] = 2;
    memcpy(blk, seed, 32);
    while (i < 2 + ps) {
        if (j == 32) {
            blk[32] = (uint8_t)(ctr >> 24); blk[33] = (uint8_t)(ctr >> 16);
            blk[34] = (uint8_t)(ctr >> 8); blk[35] = (uint8_t)ctr;
            ctr++;
            bc_sha256(blk, sizeof blk, h);
            j = 0;
        }
        if (h[j]) em[i++] = h[j];
        j++;
    }
    em[i++] = 0;
    memcpy(em + i, msg, len);
    bc_rsa_public(kern, k, out, em);
    bc_wipe(em, sizeof em);
    bc_wipe(blk, sizeof blk);
    bc_wipe(h, sizeof h);
    return 0;
}

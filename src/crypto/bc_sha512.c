/* bc_sha512.c - SHA-512 (FIPS 180-4) on 32-bit halves.
 *
 * No 64-bit arithmetic at all: on the 68k every 64-bit operation is a
 * library call in vbcc, and orlp's 64-bit SHA-512 came out wrong there
 * (found on the A1200). Each 64-bit word is a (hi, lo) pair of uint32.
 * Twice the registers, half the drama: carries are done by hand. */
#include <string.h>
#include "bc_hash.h"

/* the 80 round constants, each as (hi, lo) */
static const uint32_t K[160] = {
    0x428a2f98UL,0xd728ae22UL,0x71374491UL,0x23ef65cdUL,0xb5c0fbcfUL,0xec4d3b2fUL,0xe9b5dba5UL,0x8189dbbcUL,
    0x3956c25bUL,0xf348b538UL,0x59f111f1UL,0xb605d019UL,0x923f82a4UL,0xaf194f9bUL,0xab1c5ed5UL,0xda6d8118UL,
    0xd807aa98UL,0xa3030242UL,0x12835b01UL,0x45706fbeUL,0x243185beUL,0x4ee4b28cUL,0x550c7dc3UL,0xd5ffb4e2UL,
    0x72be5d74UL,0xf27b896fUL,0x80deb1feUL,0x3b1696b1UL,0x9bdc06a7UL,0x25c71235UL,0xc19bf174UL,0xcf692694UL,
    0xe49b69c1UL,0x9ef14ad2UL,0xefbe4786UL,0x384f25e3UL,0x0fc19dc6UL,0x8b8cd5b5UL,0x240ca1ccUL,0x77ac9c65UL,
    0x2de92c6fUL,0x592b0275UL,0x4a7484aaUL,0x6ea6e483UL,0x5cb0a9dcUL,0xbd41fbd4UL,0x76f988daUL,0x831153b5UL,
    0x983e5152UL,0xee66dfabUL,0xa831c66dUL,0x2db43210UL,0xb00327c8UL,0x98fb213fUL,0xbf597fc7UL,0xbeef0ee4UL,
    0xc6e00bf3UL,0x3da88fc2UL,0xd5a79147UL,0x930aa725UL,0x06ca6351UL,0xe003826fUL,0x14292967UL,0x0a0e6e70UL,
    0x27b70a85UL,0x46d22ffcUL,0x2e1b2138UL,0x5c26c926UL,0x4d2c6dfcUL,0x5ac42aedUL,0x53380d13UL,0x9d95b3dfUL,
    0x650a7354UL,0x8baf63deUL,0x766a0abbUL,0x3c77b2a8UL,0x81c2c92eUL,0x47edaee6UL,0x92722c85UL,0x1482353bUL,
    0xa2bfe8a1UL,0x4cf10364UL,0xa81a664bUL,0xbc423001UL,0xc24b8b70UL,0xd0f89791UL,0xc76c51a3UL,0x0654be30UL,
    0xd192e819UL,0xd6ef5218UL,0xd6990624UL,0x5565a910UL,0xf40e3585UL,0x5771202aUL,0x106aa070UL,0x32bbd1b8UL,
    0x19a4c116UL,0xb8d2d0c8UL,0x1e376c08UL,0x5141ab53UL,0x2748774cUL,0xdf8eeb99UL,0x34b0bcb5UL,0xe19b48a8UL,
    0x391c0cb3UL,0xc5c95a63UL,0x4ed8aa4aUL,0xe3418acbUL,0x5b9cca4fUL,0x7763e373UL,0x682e6ff3UL,0xd6b2b8a3UL,
    0x748f82eeUL,0x5defb2fcUL,0x78a5636fUL,0x43172f60UL,0x84c87814UL,0xa1f0ab72UL,0x8cc70208UL,0x1a6439ecUL,
    0x90befffaUL,0x23631e28UL,0xa4506cebUL,0xde82bde9UL,0xbef9a3f7UL,0xb2c67915UL,0xc67178f2UL,0xe372532bUL,
    0xca273eceUL,0xea26619cUL,0xd186b8c7UL,0x21c0c207UL,0xeada7dd6UL,0xcde0eb1eUL,0xf57d4f7fUL,0xee6ed178UL,
    0x06f067aaUL,0x72176fbaUL,0x0a637dc5UL,0xa2c898a6UL,0x113f9804UL,0xbef90daeUL,0x1b710b35UL,0x131c471bUL,
    0x28db77f5UL,0x23047d84UL,0x32caab7bUL,0x40c72493UL,0x3c9ebe0aUL,0x15c9bebcUL,0x431d67c4UL,0x9c100d4cUL,
    0x4cc5d4beUL,0xcb3e42b6UL,0x597f299cUL,0xfc657e2aUL,0x5fcb6fabUL,0x3ad6faecUL,0x6c44198cUL,0x4a475817UL
};

/* rotate right / shift right of (h, l) by a constant n, 0 < n < 32 */
#define ROTR(oh, ol, h, l, n) do { \
    oh = ((h) >> (n)) | ((l) << (32 - (n))); ol = ((l) >> (n)) | ((h) << (32 - (n))); } while (0)
/* by n + 32: swap the halves, then by n (free swap, no shifts spent) */
#define ROTR32(oh, ol, h, l, n) ROTR(oh, ol, l, h, n)
#define SHR(oh, ol, h, l, n) do { oh = (h) >> (n); ol = ((l) >> (n)) | ((h) << (32 - (n))); } while (0)
/* (h, l) += (ah, al), the carry out of the low half by unsigned compare */
#define ADD(h, l, ah, al) do { uint32_t t_ = (l) + (al); (h) += (ah) + (t_ < (l)); (l) = t_; } while (0)

/* One 128-byte block: expand the schedule to 80 pairs (sigma0 = rotr 1,
 * 8, shr 7; sigma1 = rotr 19, 61, shr 6), then 80 rounds with
 * Sigma1 = rotr 14, 18, 41 and Sigma0 = rotr 28, 34, 39. */
static void compress(uint32_t st[16], const uint8_t *p)
{
    uint32_t w[160], v[16];
    uint32_t a, b, c, d;
    int i;

    for (i = 0; i < 32; i++)
        w[i] = bc_get_be32(p + 4 * i);
    for (i = 16; i < 80; i++) {
        uint32_t s0h, s0l, s1h, s1l, th, tl;
        uint32_t xh = w[2 * (i - 15)], xl = w[2 * (i - 15) + 1];
        uint32_t yh = w[2 * (i - 2)], yl = w[2 * (i - 2) + 1];
        ROTR(s0h, s0l, xh, xl, 1);
        ROTR(th, tl, xh, xl, 8); s0h ^= th; s0l ^= tl;
        SHR(th, tl, xh, xl, 7); s0h ^= th; s0l ^= tl;
        ROTR(s1h, s1l, yh, yl, 19);
        ROTR32(th, tl, yh, yl, 29); s1h ^= th; s1l ^= tl;
        SHR(th, tl, yh, yl, 6); s1h ^= th; s1l ^= tl;
        th = w[2 * (i - 16)]; tl = w[2 * (i - 16) + 1];
        ADD(th, tl, s0h, s0l);
        ADD(th, tl, w[2 * (i - 7)], w[2 * (i - 7) + 1]);
        ADD(th, tl, s1h, s1l);
        w[2 * i] = th; w[2 * i + 1] = tl;
    }
    for (i = 0; i < 16; i++)
        v[i] = st[i];
    for (i = 0; i < 80; i++) {
        /* v: a=0,1 b=2,3 c=4,5 d=6,7 e=8,9 f=10,11 g=12,13 h=14,15 */
        uint32_t t1h = v[14], t1l = v[15], t2h, t2l, xh, xl, yh, yl;
        ROTR(xh, xl, v[8], v[9], 14);
        ROTR(yh, yl, v[8], v[9], 18); xh ^= yh; xl ^= yl;
        ROTR32(yh, yl, v[8], v[9], 9); xh ^= yh; xl ^= yl;
        ADD(t1h, t1l, xh, xl);
        xh = v[12] ^ (v[8] & (v[10] ^ v[12]));          /* Ch(e,f,g) */
        xl = v[13] ^ (v[9] & (v[11] ^ v[13]));
        ADD(t1h, t1l, xh, xl);
        ADD(t1h, t1l, K[2 * i], K[2 * i + 1]);
        ADD(t1h, t1l, w[2 * i], w[2 * i + 1]);
        ROTR(t2h, t2l, v[0], v[1], 28);
        ROTR32(yh, yl, v[0], v[1], 2); t2h ^= yh; t2l ^= yl;
        ROTR32(yh, yl, v[0], v[1], 7); t2h ^= yh; t2l ^= yl;
        a = v[0]; b = v[2]; c = v[4];                    /* Maj(a,b,c) */
        xh = (a & b) | (c & (a | b));
        a = v[1]; b = v[3]; c = v[5];
        xl = (a & b) | (c & (a | b));
        ADD(t2h, t2l, xh, xl);
        v[14] = v[12]; v[15] = v[13];
        v[12] = v[10]; v[13] = v[11];
        v[10] = v[8];  v[11] = v[9];
        d = v[6]; v[8] = d; v[9] = v[7];
        ADD(v[8], v[9], t1h, t1l);
        v[6] = v[4]; v[7] = v[5];
        v[4] = v[2]; v[5] = v[3];
        v[2] = v[0]; v[3] = v[1];
        v[0] = t1h; v[1] = t1l;
        ADD(v[0], v[1], t2h, t2l);
    }
    for (i = 0; i < 16; i += 2)
        ADD(st[i], st[i + 1], v[i], v[i + 1]);
}

void bc_sha512_init(bc_sha512_ctx *c)
{
    static const uint32_t iv[16] = {
        0x6a09e667UL, 0xf3bcc908UL, 0xbb67ae85UL, 0x84caa73bUL, 0x3c6ef372UL, 0xfe94f82bUL,
        0xa54ff53aUL, 0x5f1d36f1UL, 0x510e527fUL, 0xade682d1UL, 0x9b05688cUL, 0x2b3e6c1fUL,
        0x1f83d9abUL, 0xfb41bd6bUL, 0x5be0cd19UL, 0x137e2179UL };
    memcpy(c->st, iv, sizeof iv);
    c->len_lo = c->len_hi = 0;
    c->used = 0;
}

/* full blocks straight from the caller's buffer while buf is empty,
 * everything else through buf: no copy where none is needed */
void bc_sha512_update(bc_sha512_ctx *c, const uint8_t *m, size_t len)
{
    uint32_t add = (uint32_t)len;
    c->len_lo += add;
    if (c->len_lo < add) c->len_hi++;
    while (len) {
        if (c->used == 0 && len >= 128) {
            compress(c->st, m);
            m += 128;
            len -= 128;
        } else {
            size_t n = 128 - c->used;
            if (n > len) n = len;
            memcpy(c->buf + c->used, m, n);
            c->used += n;
            m += n;
            len -= n;
            if (c->used == 128) {
                compress(c->st, c->buf);
                c->used = 0;
            }
        }
    }
}

/* 0x80, zero pad to 112, the 128-bit big-endian bit length (the top
 * 64 bits stay zero), last compress */
void bc_sha512_final(bc_sha512_ctx *c, uint8_t out[64])
{
    uint32_t bits_hi = (c->len_hi << 3) | (c->len_lo >> 29), bits_lo = c->len_lo << 3;
    int i;
    c->buf[c->used++] = 0x80;
    if (c->used > 112) {
        memset(c->buf + c->used, 0, 128 - c->used);
        compress(c->st, c->buf);
        c->used = 0;
    }
    memset(c->buf + c->used, 0, 120 - c->used);
    bc_put_be32(c->buf + 120, bits_hi);
    bc_put_be32(c->buf + 124, bits_lo);
    compress(c->st, c->buf);
    for (i = 0; i < 16; i++)
        bc_put_be32(out + 4 * i, c->st[i]);
}

void bc_sha512(const uint8_t *m, size_t len, uint8_t out[64])
{
    bc_sha512_ctx c;
    bc_sha512_init(&c);
    bc_sha512_update(&c, m, len);
    bc_sha512_final(&c, out);
}

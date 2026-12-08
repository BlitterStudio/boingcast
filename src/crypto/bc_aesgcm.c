/* bc_aesgcm.c - AES-128-GCM. See bc_aesgcm.h.
 *
 * AES straight from FIPS 197: SubBytes through one 256-byte table,
 * ShiftRows, MixColumns with xtime. GCM from SP 800-38D: counter mode from
 * J0 + 1, GHASH over the padded AAD, the padded ciphertext and the two bit
 * lengths, the tag masked with E(K, J0). */
#include <string.h>
#include "bc_aesgcm.h"
#include "bc_crypto_ref.h"

static const uint8_t sbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16
};

static uint8_t xtime(uint8_t x) { return (uint8_t)((x << 1) ^ ((x >> 7) * 0x1b)); }

void bc_aes128_encrypt(const bc_aesgcm *g, const uint8_t in[16], uint8_t out[16])
{
    uint8_t s[16], t[16];
    int r, i;
    for (i = 0; i < 16; i++) s[i] = in[i] ^ g->rk[i];
    for (r = 1; r <= 10; r++) {
        /* SubBytes and ShiftRows in one go: byte (row, col) comes from
         * column col + row */
        for (i = 0; i < 16; i++) t[i] = sbox[s[(i + 4 * (i & 3)) & 15]];
        if (r < 10) {
            for (i = 0; i < 16; i += 4) {   /* MixColumns */
                uint8_t a = t[i], b = t[i + 1], c = t[i + 2], d = t[i + 3], e = a ^ b ^ c ^ d;
                s[i] = a ^ e ^ xtime(a ^ b);
                s[i + 1] = b ^ e ^ xtime(b ^ c);
                s[i + 2] = c ^ e ^ xtime(c ^ d);
                s[i + 3] = d ^ e ^ xtime(d ^ a);
            }
        } else {
            memcpy(s, t, 16);
        }
        for (i = 0; i < 16; i++) s[i] ^= g->rk[16 * r + i];
    }
    memcpy(out, s, 16);
    bc_wipe(s, sizeof s);
    bc_wipe(t, sizeof t);
}

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

void bc_aesgcm_init(bc_aesgcm *g, const uint8_t key[16])
{
    uint8_t zero[16], rcon = 1;
    int i;
    memcpy(g->rk, key, 16);
    for (i = 16; i < 176; i += 4) {
        uint8_t t0 = g->rk[i - 4], t1 = g->rk[i - 3], t2 = g->rk[i - 2], t3 = g->rk[i - 1];
        if (!(i & 15)) {                    /* RotWord, SubWord, Rcon */
            uint8_t x = t0;
            t0 = sbox[t1] ^ rcon; t1 = sbox[t2]; t2 = sbox[t3]; t3 = sbox[x];
            rcon = xtime(rcon);
        }
        g->rk[i] = g->rk[i - 16] ^ t0;
        g->rk[i + 1] = g->rk[i - 15] ^ t1;
        g->rk[i + 2] = g->rk[i - 14] ^ t2;
        g->rk[i + 3] = g->rk[i - 13] ^ t3;
    }
    memset(zero, 0, 16);
    bc_aes128_encrypt(g, zero, zero);
    for (i = 0; i < 4; i++) g->h[i] = be32(zero + 4 * i);
    bc_wipe(zero, sizeof zero);
}

/* y = (y xor block) * H in GF(2^128), GCM's bit order: bit 0 is the top
 * bit of the first byte, and x^128 = x^7 + x^2 + x + 1 folds in as 0xE1
 * at the top */
static void ghash_block(const bc_aesgcm *g, uint32_t y[4], const uint8_t b[16])
{
    uint32_t v[4], z[4] = { 0, 0, 0, 0 }, x[4];
    int i, j;
    for (i = 0; i < 4; i++) { x[i] = y[i] ^ be32(b + 4 * i); v[i] = g->h[i]; }
    for (i = 0; i < 4; i++) {
        uint32_t w = x[i];
        for (j = 0; j < 32; j++) {
            uint32_t m = 0UL - (w >> 31), lsb = 0UL - (v[3] & 1);
            z[0] ^= v[0] & m; z[1] ^= v[1] & m; z[2] ^= v[2] & m; z[3] ^= v[3] & m;
            v[3] = v[3] >> 1 | v[2] << 31;
            v[2] = v[2] >> 1 | v[1] << 31;
            v[1] = v[1] >> 1 | v[0] << 31;
            v[0] = (v[0] >> 1) ^ (0xE1000000UL & lsb);
            w <<= 1;
        }
    }
    for (i = 0; i < 4; i++) y[i] = z[i];
    bc_wipe(v, sizeof v);
    bc_wipe(z, sizeof z);
    bc_wipe(x, sizeof x);
}

static void ghash(const bc_aesgcm *g, uint32_t y[4], const uint8_t *d, size_t n)
{
    uint8_t last[16];
    while (n >= 16) {
        ghash_block(g, y, d);
        d += 16;
        n -= 16;
    }
    if (n) {                                /* the rest, padded with zeros */
        memset(last, 0, 16);
        memcpy(last, d, n);
        ghash_block(g, y, last);
    }
}

/* counter mode from counter block number ctr (J0 is number 1) */
static void ctr_xor(const bc_aesgcm *g, const uint8_t nonce[12], uint32_t ctr,
                    const uint8_t *in, size_t n, uint8_t *out)
{
    uint8_t cb[16], ks[16];
    size_t i;
    memcpy(cb, nonce, 12);
    while (n) {
        size_t take = n < 16 ? n : 16;
        cb[12] = (uint8_t)(ctr >> 24); cb[13] = (uint8_t)(ctr >> 16);
        cb[14] = (uint8_t)(ctr >> 8);  cb[15] = (uint8_t)ctr;
        bc_aes128_encrypt(g, cb, ks);
        for (i = 0; i < take; i++) out[i] = in[i] ^ ks[i];
        in += take; out += take; n -= take;
        ctr++;
    }
    bc_wipe(ks, sizeof ks);
}

static void tag_of(const bc_aesgcm *g, const uint8_t nonce[12], const uint8_t *aad, size_t aad_len,
                   const uint8_t *ct, size_t n, uint8_t tag[16])
{
    uint32_t y[4] = { 0, 0, 0, 0 };
    uint8_t len[16], mask[16];
    int i;
    ghash(g, y, aad, aad_len);
    ghash(g, y, ct, n);
    memset(len, 0, 16);                     /* the two lengths in bits, 64 bits each */
    len[3] = (uint8_t)(aad_len >> 29); len[4] = (uint8_t)(aad_len >> 21);
    len[5] = (uint8_t)(aad_len >> 13); len[6] = (uint8_t)(aad_len >> 5);
    len[7] = (uint8_t)(aad_len << 3);
    len[11] = (uint8_t)(n >> 29); len[12] = (uint8_t)(n >> 21);
    len[13] = (uint8_t)(n >> 13); len[14] = (uint8_t)(n >> 5);
    len[15] = (uint8_t)(n << 3);
    ghash_block(g, y, len);
    memset(mask, 0, 16);
    ctr_xor(g, nonce, 1, mask, 16, mask);   /* E(K, J0) */
    for (i = 0; i < 4; i++) {
        tag[4 * i] = (uint8_t)(y[i] >> 24) ^ mask[4 * i];
        tag[4 * i + 1] = (uint8_t)(y[i] >> 16) ^ mask[4 * i + 1];
        tag[4 * i + 2] = (uint8_t)(y[i] >> 8) ^ mask[4 * i + 2];
        tag[4 * i + 3] = (uint8_t)y[i] ^ mask[4 * i + 3];
    }
    bc_wipe(mask, sizeof mask);
    bc_wipe(y, sizeof y);
}

void bc_aesgcm_seal(const bc_aesgcm *g, const uint8_t nonce[12], const uint8_t *aad, size_t aad_len,
                    const uint8_t *pt, size_t n, uint8_t *out)
{
    ctr_xor(g, nonce, 2, pt, n, out);
    tag_of(g, nonce, aad, aad_len, out, n, out + n);
}

int bc_aesgcm_open(const bc_aesgcm *g, const uint8_t nonce[12], const uint8_t *aad, size_t aad_len,
                   const uint8_t *ct, size_t n, uint8_t *out)
{
    uint8_t tag[16], diff = 0;
    int i;
    tag_of(g, nonce, aad, aad_len, ct, n, tag);
    for (i = 0; i < 16; i++) diff |= tag[i] ^ ct[n + i];   /* no early way out */
    if (diff)
        return -1;
    ctr_xor(g, nonce, 2, ct, n, out);
    return 0;
}

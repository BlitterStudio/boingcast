/* bc_poly1305.c - Poly1305 (RFC 8439): C reference kernel in radix 2^26
 * (the 32-bit layout of poly1305-donna, public domain) and the streaming
 * wrapper that feeds the selected kernel full blocks.
 *
 * Polynomial evaluation mod 2^130 - 5, sixteen bytes at a time. Kudos to
 * donna for the five-limb trick: the "times 5" folds the overflow back in
 * without a single division. */
#include "bc_crypto_ref.h"

#define M26 0x3ffffffUL

/* n full blocks: h = (h + block + hibit) * r mod 2^130 - 5. hibit is
 * 1 << 24 (bit 128 in limb 4) for full blocks, 0 for the padded last one.
 * s1..s4 = 5*r carry the wrap of the high products back to the bottom. */
void bc_poly1305_blocks_c(uint32_t h[5], const uint32_t r[5],
                          const uint8_t *m, size_t n, uint32_t hibit)
{
    uint32_t r0 = r[0], r1 = r[1], r2 = r[2], r3 = r[3], r4 = r[4];
    uint32_t s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
    uint32_t h0 = h[0], h1 = h[1], h2 = h[2], h3 = h[3], h4 = h[4];

    while (n--) {
        uint32_t t0 = bc_get_le32(m), t1 = bc_get_le32(m + 4);
        uint32_t t2 = bc_get_le32(m + 8), t3 = bc_get_le32(m + 12);
        uint64_t d0, d1, d2, d3, d4;
        uint32_t c;

        h0 += t0 & M26;
        h1 += ((t0 >> 26) | (t1 << 6)) & M26;
        h2 += ((t1 >> 20) | (t2 << 12)) & M26;
        h3 += ((t2 >> 14) | (t3 << 18)) & M26;
        h4 += (t3 >> 8) | hibit;

        d0 = (uint64_t)h0 * r0 + (uint64_t)h1 * s4 + (uint64_t)h2 * s3 +
             (uint64_t)h3 * s2 + (uint64_t)h4 * s1;
        d1 = (uint64_t)h0 * r1 + (uint64_t)h1 * r0 + (uint64_t)h2 * s4 +
             (uint64_t)h3 * s3 + (uint64_t)h4 * s2;
        d2 = (uint64_t)h0 * r2 + (uint64_t)h1 * r1 + (uint64_t)h2 * r0 +
             (uint64_t)h3 * s4 + (uint64_t)h4 * s3;
        d3 = (uint64_t)h0 * r3 + (uint64_t)h1 * r2 + (uint64_t)h2 * r1 +
             (uint64_t)h3 * r0 + (uint64_t)h4 * s4;
        d4 = (uint64_t)h0 * r4 + (uint64_t)h1 * r3 + (uint64_t)h2 * r2 +
             (uint64_t)h3 * r1 + (uint64_t)h4 * r0;

        c = (uint32_t)(d0 >> 26); h0 = (uint32_t)d0 & M26;
        d1 += c; c = (uint32_t)(d1 >> 26); h1 = (uint32_t)d1 & M26;
        d2 += c; c = (uint32_t)(d2 >> 26); h2 = (uint32_t)d2 & M26;
        d3 += c; c = (uint32_t)(d3 >> 26); h3 = (uint32_t)d3 & M26;
        d4 += c; c = (uint32_t)(d4 >> 26); h4 = (uint32_t)d4 & M26;
        h0 += c * 5; c = h0 >> 26; h0 &= M26;
        h1 += c;
        m += 16;
    }
    h[0] = h0; h[1] = h1; h[2] = h2; h[3] = h3; h[4] = h4;
}

/* Split the one-time key: r (first 16 bytes, clamped per RFC 8439 while
 * being cut into 26-bit limbs) and the pad s (last 16 bytes). */
void bc_poly1305_init(bc_poly1305 *p, const bc_kernels *k, const uint8_t key[32])
{
    uint32_t t0 = bc_get_le32(key), t1 = bc_get_le32(key + 4);
    uint32_t t2 = bc_get_le32(key + 8), t3 = bc_get_le32(key + 12);
    int i;

    p->k = k;
    p->r[0] = t0 & 0x3ffffffUL;
    p->r[1] = ((t0 >> 26) | (t1 << 6)) & 0x3ffff03UL;
    p->r[2] = ((t1 >> 20) | (t2 << 12)) & 0x3ffc0ffUL;
    p->r[3] = ((t2 >> 14) | (t3 << 18)) & 0x3f03fffUL;
    p->r[4] = (t3 >> 8) & 0x00fffffUL;
    for (i = 0; i < 5; i++)
        p->h[i] = 0;
    for (i = 0; i < 4; i++)
        p->pad[i] = bc_get_le32(key + 16 + 4 * i);
    p->used = 0;
}

/* Stream bytes in: top up a partial block first, hand every full block to
 * the kernel in one call, keep the leftover in buf for next time. */
void bc_poly1305_update(bc_poly1305 *p, const uint8_t *m, size_t len)
{
    size_t full;

    if (p->used) {
        while (p->used < 16 && len) {
            p->buf[p->used++] = *m++;
            len--;
        }
        if (p->used < 16)
            return;
        p->k->poly1305_blocks(p->h, p->r, p->buf, 1, 1UL << 24);
        p->used = 0;
    }
    full = len >> 4;
    if (full) {
        p->k->poly1305_blocks(p->h, p->r, m, full, 1UL << 24);
        m += full << 4;
        len &= 15;
    }
    while (len--)
        p->buf[p->used++] = *m++;
}

/* Zero bytes up to the next 16-byte boundary (the AEAD padding). */
void bc_poly1305_pad16(bc_poly1305 *p)
{
    static const uint8_t zero[16] = { 0 };
    if (p->used)
        bc_poly1305_update(p, zero, 16 - p->used);
}

/* Finish: the last partial block gets its 0x01 terminator (and hibit 0),
 * h is fully carried, reduced mod p in constant time (h - p selected by
 * mask, no branch), packed to 128 bits and the pad s added mod 2^128. */
void bc_poly1305_final(bc_poly1305 *p, uint8_t tag[16])
{
    uint32_t h0, h1, h2, h3, h4, c, g0, g1, g2, g3, g4, mask;

    if (p->used) {
        size_t i = p->used;
        p->buf[i++] = 1;
        while (i < 16)
            p->buf[i++] = 0;
        p->k->poly1305_blocks(p->h, p->r, p->buf, 1, 0);
    }
    h0 = p->h[0]; h1 = p->h[1]; h2 = p->h[2]; h3 = p->h[3]; h4 = p->h[4];

    c = h1 >> 26; h1 &= M26; h2 += c;
    c = h2 >> 26; h2 &= M26; h3 += c;
    c = h3 >> 26; h3 &= M26; h4 += c;
    c = h4 >> 26; h4 &= M26; h0 += c * 5;
    c = h0 >> 26; h0 &= M26; h1 += c;

    g0 = h0 + 5; c = g0 >> 26; g0 &= M26;
    g1 = h1 + c; c = g1 >> 26; g1 &= M26;
    g2 = h2 + c; c = g2 >> 26; g2 &= M26;
    g3 = h3 + c; c = g3 >> 26; g3 &= M26;
    g4 = h4 + c - (1UL << 26);

    mask = (g4 >> 31) - 1;          /* all ones if h >= p: select without a branch */
    g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
    mask = ~mask;
    h0 = (h0 & mask) | g0; h1 = (h1 & mask) | g1; h2 = (h2 & mask) | g2;
    h3 = (h3 & mask) | g3; h4 = (h4 & mask) | g4;

    h0 = h0 | (h1 << 26);
    h1 = (h1 >> 6) | (h2 << 20);
    h2 = (h2 >> 12) | (h3 << 14);
    h3 = (h3 >> 18) | (h4 << 8);

    /* + pad mod 2^128, the carry by comparison: no 64-bit type in the part
     * every kernel shares */
    h0 += p->pad[0]; c = h0 < p->pad[0];
    h1 += c; c = h1 < c; h1 += p->pad[1]; c |= h1 < p->pad[1];
    h2 += c; c = h2 < c; h2 += p->pad[2]; c |= h2 < p->pad[2];
    h3 += c; h3 += p->pad[3];

    bc_put_le32(tag, h0); bc_put_le32(tag + 4, h1);
    bc_put_le32(tag + 8, h2); bc_put_le32(tag + 12, h3);
}

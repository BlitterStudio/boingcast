/* bc_narrow.c - kernels with 32-bit products only, for the 68060 (its
 * 32x32->64 mulu.l traps into 68060.library, and vbcc turns every 64-bit
 * product of the reference kernels into exactly that). Same interfaces and
 * results as the C reference kernels.
 *
 * The fastest 68k Motorola ever built, tripping over one instruction: so we
 * cut the numbers smaller until every product fits in a register again.
 * More multiplies, zero traps.
 *
 * Poly1305: the radix-2^26 state is converted to twelve 11-bit limbs (132
 * bits; 2^132 = 20 mod 2^130 - 5), so h*r products stay below 2^22 * 20 and
 * a row of twelve fits 32 bits.
 * Montgomery: CIOS over 16-bit halves of the 32-bit limbs; R and the
 * operands stay the same, m0inv's low half is the 16-bit inverse. */
#include "bc_crypto_ref.h"
#include "bc_bignum.h"

#define L 12
#define M11 0x7FFUL

/* radix 2^26 (5 limbs) -> radix 2^11 (12 limbs), bit by bit position */
static void to11(uint32_t *x11, const uint32_t h[5])
{
    uint32_t w[5];
    int i, bit = 0;
    for (i = 0; i < 5; i++) w[i] = h[i];
    /* h as a 130-bit number in radix 2^26 -> radix 2^11 */
    for (i = 0; i < L; i++) {
        int limb = bit / 26, off = bit % 26;
        uint32_t v = w[limb] >> off;
        if (off > 15 && limb + 1 < 5) v |= w[limb + 1] << (26 - off);
        x11[i] = v & M11;
        bit += 11;
    }
}

/* and back again: twelve 11-bit limbs folded into five 26-bit ones */
static void from11(uint32_t h[5], const uint32_t *x11)
{
    int i;
    for (i = 0; i < 5; i++) h[i] = 0;
    for (i = 0; i < L; i++) {
        int bit = i * 11, limb = bit / 26, off = bit % 26;
        h[limb] |= (x11[i] << off) & 0x3FFFFFFUL;
        if (off > 15 && limb + 1 < 5) h[limb + 1] |= x11[i] >> (26 - off);
    }
}

/* bc_poly1305_blocks_c in narrow form: convert in, run every block in
 * radix 2^11 (r20 = 20*r carries the wrap past bit 132), convert out. */
void bc_poly1305_blocks_n(uint32_t h26[5], const uint32_t r26[5],
                          const uint8_t *m, size_t n, uint32_t hibit)
{
    uint32_t h[L], r[L], r20[L], d[L];
    int i, j;

    /* h may carry a little above 26 bits per limb: normalise first */
    {
        uint32_t t[5], c;
        for (i = 0; i < 5; i++) t[i] = h26[i];
        c = t[0] >> 26; t[0] &= 0x3FFFFFFUL; t[1] += c;
        c = t[1] >> 26; t[1] &= 0x3FFFFFFUL; t[2] += c;
        c = t[2] >> 26; t[2] &= 0x3FFFFFFUL; t[3] += c;
        c = t[3] >> 26; t[3] &= 0x3FFFFFFUL; t[4] += c;
        c = t[4] >> 26; t[4] &= 0x3FFFFFFUL; t[0] += c * 5;
        c = t[0] >> 26; t[0] &= 0x3FFFFFFUL; t[1] += c;
        to11(h, t);
    }
    to11(r, r26);
    for (i = 0; i < L; i++) r20[i] = r[i] * 20;

    while (n--) {
        uint32_t t[4], c;
        uint8_t blk[17];
        for (i = 0; i < 16; i++) blk[i] = m[i];
        blk[16] = hibit ? 1 : 0;
        for (i = 0; i < 4; i++) t[i] = bc_get_le32(blk + 4 * i);
        /* add the 129-bit block in radix 2^11 */
        for (i = 0; i < L; i++) {
            int bit = i * 11, w = bit / 32, off = bit % 32;
            uint32_t v = w < 4 ? t[w] >> off : 0;
            if (off > 21 && w + 1 < 4) v |= t[w + 1] << (32 - off);
            if (bit <= 128 && bit + 11 > 128) v |= (uint32_t)blk[16] << (128 - bit);
            h[i] += v & M11;
        }
        /* d = h * r mod (2^132 = 20) */
        for (i = 0; i < L; i++) {
            uint32_t s = 0;
            for (j = 0; j <= i; j++) s += h[j] * r[i - j];
            for (j = i + 1; j < L; j++) s += h[j] * r20[L + i - j];
            d[i] = s;
        }
        /* carry, with the wrap from the top back to limb 0 (x20) */
        c = 0;
        for (i = 0; i < L; i++) {
            d[i] += c;
            c = d[i] >> 11;
            h[i] = d[i] & M11;
        }
        h[0] += c * 20;
        c = h[0] >> 11; h[0] &= M11; h[1] += c;
        m += 16;
    }
    /* back to radix 2^26, reduced so the C finish sees a normal state */
    {
        uint32_t c;
        for (i = 0; i < L - 1; i++) { c = h[i] >> 11; h[i] &= M11; h[i + 1] += c; }
        c = h[L - 1] >> 11; h[L - 1] &= M11; h[0] += c * 20;
        c = h[0] >> 11; h[0] &= M11; h[1] += c;
        /* bits 130 and 131 live in limb 11 (bits 121..131): fold them */
        c = h[L - 1] >> 9; h[L - 1] &= 0x1FF; h[0] += c * 5;
        for (i = 0; i < L - 1; i++) { c = h[i] >> 11; h[i] &= M11; h[i + 1] += c; }
    }
    from11(h26, h);
}

/* bc_mont_mul_c on 16-bit digits: the 32-bit limbs are split into halves,
 * so every product is 16x16->32 and the '060 never hits the trap.
 * Same CIOS loop, same final conditional subtract, packed back to longs. */
void bc_mont_mul_n(uint32_t *out, const uint32_t *a32, const uint32_t *b32,
                   const uint32_t *m32, uint32_t m0inv32, size_t nw)
{
    uint16_t a[2 * BC_BN_MAXW], b[2 * BC_BN_MAXW], m[2 * BC_BN_MAXW];
    uint32_t t[2 * BC_BN_MAXW + 2];
    uint32_t m0inv = m0inv32 & 0xFFFF;
    size_t n = 2 * nw, i, j;

    for (i = 0; i < nw; i++) {
        a[2 * i] = (uint16_t)a32[i]; a[2 * i + 1] = (uint16_t)(a32[i] >> 16);
        b[2 * i] = (uint16_t)b32[i]; b[2 * i + 1] = (uint16_t)(b32[i] >> 16);
        m[2 * i] = (uint16_t)m32[i]; m[2 * i + 1] = (uint16_t)(m32[i] >> 16);
    }
    for (i = 0; i < n + 2; i++) t[i] = 0;
    for (i = 0; i < n; i++) {
        uint32_t c = 0, s, q;
        for (j = 0; j < n; j++) {
            s = t[j] + (uint32_t)a[j] * b[i] + c;     /* < 2^16 + 2^32-2^17+1 + 2^16 */
            t[j] = s & 0xFFFF;
            c = s >> 16;
        }
        s = t[n] + c;
        t[n] = s & 0xFFFF;
        t[n + 1] = s >> 16;
        q = (t[0] * m0inv) & 0xFFFF;
        s = t[0] + q * m[0];
        c = s >> 16;
        for (j = 1; j < n; j++) {
            s = t[j] + q * m[j] + c;
            t[j - 1] = s & 0xFFFF;
            c = s >> 16;
        }
        s = t[n] + c;
        t[n - 1] = s & 0xFFFF;
        t[n] = t[n + 1] + (s >> 16);
    }
    /* t < 2m: subtract once if t >= m */
    {
        int ge = t[n] != 0;
        if (!ge) {
            ge = 1;
            for (i = n; i-- > 0;) {
                if (t[i] != m[i]) { ge = t[i] > m[i]; break; }
            }
        }
        if (ge) {
            uint32_t borrow = 0;
            for (i = 0; i < n; i++) {
                uint32_t d = t[i] - m[i] - borrow;
                borrow = (d >> 16) & 1;
                t[i] = d & 0xFFFF;
            }
        }
    }
    for (i = 0; i < nw; i++)
        out[i] = t[2 * i] | (t[2 * i + 1] << 16);
}

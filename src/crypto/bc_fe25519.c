/* bc_fe25519.c - GF(2^255 - 19) in eight 32-bit limbs (see bc_fe25519.h).
 *
 * The C twins of the assembler kernels in m68k/fe25519_68k.s, and the parts
 * that are not worth assembler: conversions, inversion, constant-flow
 * moves. The whole trick: 2^256 = 38, and patience. */
#include <string.h>
#include "bc_fe25519.h"
#include "bc_selftest_fe.h"

/* h += c * 38, c below 2^24: ripple once; a second carry leaves limb 0 so
 * small that the last 38 cannot ripple again */
static void fold(uint32_t *h, uint32_t c)
{
    int i;
    c *= 38;
    for (i = 0; i < 8; i++) {
        uint32_t s = h[i] + c;
        c = s < c;
        h[i] = s;
    }
    h[0] += (0 - c) & 38;
}

static void add_c(uint32_t *h, const uint32_t *f, const uint32_t *g)
{
    uint32_t c = 0, s, r;
    int i;
    for (i = 0; i < 8; i++) {
        s = f[i] + c;
        c = s < c;
        r = s + g[i];
        c += r < s;
        h[i] = r;
    }
    fold(h, c);
}

/* f - g; a borrow is worth 2^256 = 38 too much, so 38 goes off again */
static void sub_c(uint32_t *h, const uint32_t *f, const uint32_t *g)
{
    uint32_t b = 0, x, s, r;
    int i;
    for (i = 0; i < 8; i++) {
        x = f[i];
        s = x - b;
        b = s > x;
        r = s - g[i];
        b += r > s;
        h[i] = r;
    }
    b = (0 - b) & 38;
    for (i = 0; i < 8; i++) {
        s = h[i];
        r = s - b;
        b = r > s;
        h[i] = r;
    }
    h[0] -= (0 - b) & 38;
}

/* sixteen limbs to eight: low + 38 * high, 64-bit products */
static void reduce_c(uint32_t *h, const uint32_t *t)
{
    uint64_t s = 0;
    int i;
    for (i = 0; i < 8; i++) {
        s += (uint64_t)t[i + 8] * 38UL + t[i];
        h[i] = (uint32_t)s;
        s >>= 32;
    }
    fold(h, (uint32_t)s);
}

static void mul_c(uint32_t *h, const uint32_t *f, const uint32_t *g)
{
    uint32_t t[16];
    uint64_t s;
    int i, j;
    for (i = 0; i < 16; i++) t[i] = 0;
    for (i = 0; i < 8; i++) {
        s = 0;
        for (j = 0; j < 8; j++) {
            s += (uint64_t)f[j] * g[i] + t[i + j];
            t[i + j] = (uint32_t)s;
            s >>= 32;
        }
        t[i + 8] = (uint32_t)s;
    }
    reduce_c(h, t);
}

static void sq_c(uint32_t *h, const uint32_t *f) { mul_c(h, f, f); }

static void mul121666_c(uint32_t *h, const uint32_t *f)
{
    uint64_t s = 0;
    int i;
    for (i = 0; i < 8; i++) {
        s += (uint64_t)f[i] * 121666UL;
        h[i] = (uint32_t)s;
        s >>= 32;
    }
    fold(h, (uint32_t)s);
}

/* The narrow set: sixteen 16-bit digits, every product fits 32 bits. */
static void split(uint16_t *d, const uint32_t *f)
{
    int i;
    for (i = 0; i < 8; i++) {
        d[2 * i] = (uint16_t)f[i];
        d[2 * i + 1] = (uint16_t)(f[i] >> 16);
    }
}

static void join(uint32_t *h, const uint16_t *d)
{
    int i;
    for (i = 0; i < 8; i++)
        h[i] = d[2 * i] | ((uint32_t)d[2 * i + 1] << 16);
}

static void mul_n(uint32_t *h, const uint32_t *f, const uint32_t *g)
{
    uint16_t a[16], b[16], t[32];
    uint32_t s;
    int i, j;
    split(a, f);
    split(b, g);
    for (i = 0; i < 32; i++) t[i] = 0;
    for (i = 0; i < 16; i++) {
        s = 0;
        for (j = 0; j < 16; j++) {
            s += (uint32_t)a[j] * b[i] + t[i + j];      /* fits: 65535^2 + 2 * 65535 */
            t[i + j] = (uint16_t)s;
            s >>= 16;
        }
        t[i + 16] = (uint16_t)s;
    }
    s = 0;
    for (i = 0; i < 16; i++) {
        s += (uint32_t)t[i + 16] * 38U + t[i];
        t[i] = (uint16_t)s;
        s >>= 16;
    }
    join(h, t);
    fold(h, s);
}

static void sq_n(uint32_t *h, const uint32_t *f) { mul_n(h, f, f); }

/* 121666 = 65536 + 56130: one product per digit plus the digit below */
static void mul121666_n(uint32_t *h, const uint32_t *f)
{
    uint16_t a[16], t[16];
    uint32_t s = 0, below = 0;
    int i;
    split(a, f);
    for (i = 0; i < 16; i++) {
        s += (uint32_t)a[i] * 56130U + below;
        below = a[i];
        t[i] = (uint16_t)s;
        s >>= 16;
    }
    join(h, t);
    fold(h, s + below);
}

const bc_fe_kernels bc_fe_kernels_c = { BC_T_C, mul_c, sq_c, mul121666_c, add_c, sub_c };
const bc_fe_kernels bc_fe_kernels_n = { BC_T_060, mul_n, sq_n, mul121666_n, add_c, sub_c };
bc_fe_kernels bc_fe_k = { BC_T_060, mul_n, sq_n, mul121666_n, add_c, sub_c };

void bc_fe_0(uint32_t *h)
{
    int i;
    for (i = 0; i < 8; i++) h[i] = 0;
}

void bc_fe_1(uint32_t *h)
{
    bc_fe_0(h);
    h[0] = 1;
}

void bc_fe_copy(uint32_t *h, const uint32_t *f)
{
    int i;
    for (i = 0; i < 8; i++) h[i] = f[i];
}

void bc_fe_cmov(uint32_t *f, const uint32_t *g, unsigned int b)
{
    uint32_t mask = 0 - (uint32_t)b;
    int i;
    for (i = 0; i < 8; i++)
        f[i] ^= mask & (f[i] ^ g[i]);
}

void bc_fe_cswap(uint32_t *f, uint32_t *g, unsigned int b)
{
    uint32_t mask = 0 - (uint32_t)b, x;
    int i;
    for (i = 0; i < 8; i++) {
        x = mask & (f[i] ^ g[i]);
        f[i] ^= x;
        g[i] ^= x;
    }
}

void bc_fe_frombytes(uint32_t *h, const uint8_t *s)
{
    int i;
    for (i = 0; i < 8; i++)
        h[i] = bc_get_le32(s + 4 * i);
    h[7] &= 0x7FFFFFFFUL;
}

/* t += c, limb by limb */
static void ripple(uint32_t *t, uint32_t c)
{
    int i;
    for (i = 0; i < 8; i++) {
        uint32_t s = t[i] + c;
        c = s < c;
        t[i] = s;
    }
}

void bc_fe_tobytes(uint8_t *s, const uint32_t *f)
{
    bc_fe t, u;
    int i;
    bc_fe_copy(t, f);
    for (i = 0; i < 2; i++) {            /* twice: below 2^255 after that */
        uint32_t c = t[7] >> 31;
        t[7] &= 0x7FFFFFFFUL;
        ripple(t, c * 19);
    }
    bc_fe_copy(u, t);                    /* t >= p exactly if t + 19 reaches 2^255 */
    ripple(u, 19);
    i = (int)(u[7] >> 31);
    u[7] &= 0x7FFFFFFFUL;
    bc_fe_cmov(t, u, (unsigned int)i);
    for (i = 0; i < 8; i++)
        bc_put_le32(s + 4 * i, t[i]);
}

int bc_fe_isnegative(const uint32_t *f)
{
    uint8_t s[32];
    bc_fe_tobytes(s, f);
    return s[0] & 1;
}

int bc_fe_isnonzero(const uint32_t *f)
{
    uint8_t s[32], acc = 0;
    int i;
    bc_fe_tobytes(s, f);
    for (i = 0; i < 32; i++) acc |= s[i];
    return acc != 0;
}

void bc_fe_neg(uint32_t *h, const uint32_t *f)
{
    static const bc_fe zero = { 0 };
    bc_fe_k.sub(h, zero, f);
}

void bc_fe_sq2(uint32_t *h, const uint32_t *f)
{
    bc_fe_k.sq(h, f);
    bc_fe_k.add(h, h, h);
}

/* out = z^(2^n), n >= 1 */
static void sqn(uint32_t *out, const uint32_t *z, int n)
{
    bc_fe_k.sq(out, z);
    while (--n)
        bc_fe_k.sq(out, out);
}

/* The common part of both chains: out = z^(2^250 - 1), z11 = z^11. The
 * exponent is the modulus and public; the base never steers anything.
 * out and z11 must not be z. */
static void pow_250(uint32_t *out, uint32_t *z11, const uint32_t *z)
{
    bc_fe a, b, t;
    sqn(a, z, 1);                                        /* 2 */
    sqn(b, a, 2);                                        /* 8 */
    bc_fe_k.mul(b, b, z);                                /* 9 */
    bc_fe_k.mul(z11, b, a);                              /* 11 */
    sqn(t, z11, 1);                                      /* 22 */
    bc_fe_k.mul(b, b, t);                                /* 31 = 2^5 - 1 */
    sqn(t, b, 5);
    bc_fe_k.mul(b, t, b);                                /* 2^10 - 1 */
    sqn(t, b, 10);
    bc_fe_k.mul(a, t, b);                                /* 2^20 - 1 */
    sqn(t, a, 20);
    bc_fe_k.mul(t, t, a);                                /* 2^40 - 1 */
    sqn(t, t, 10);
    bc_fe_k.mul(b, t, b);                                /* 2^50 - 1 */
    sqn(t, b, 50);
    bc_fe_k.mul(a, t, b);                                /* 2^100 - 1 */
    sqn(t, a, 100);
    bc_fe_k.mul(t, t, a);                                /* 2^200 - 1 */
    sqn(t, t, 50);
    bc_fe_k.mul(out, t, b);                              /* 2^250 - 1 */
}

void bc_fe_invert(uint32_t *out, const uint32_t *z)
{
    bc_fe t, z11;
    pow_250(t, z11, z);
    sqn(t, t, 5);
    bc_fe_k.mul(out, t, z11);                            /* 2^255 - 21 = p - 2 */
}

void bc_fe_pow22523(uint32_t *out, const uint32_t *z)
{
    bc_fe t, z11;
    pow_250(t, z11, z);
    sqn(t, t, 2);
    bc_fe_k.mul(out, t, z);                              /* 2^252 - 3 */
}

/* the result of one kernel call, fully reduced, against the known answer */
static int same(const uint32_t *h, const uint8_t *want)
{
    uint8_t s[32];
    bc_fe_tobytes(s, h);
    return memcmp(s, want, 32) == 0;
}

int bc_fe_selftest(const bc_fe_kernels *k)
{
    bc_fe h;
    size_t i;
    for (i = 0; i < sizeof st_fe / sizeof st_fe[0]; i++) {
        const uint32_t *f = st_fe[i].f, *g = st_fe[i].g;
        k->mul(h, f, g);
        if (!same(h, st_fe[i].mul)) return -1;
        bc_fe_copy(h, f);
        k->mul(h, h, g);                                 /* out == first */
        if (!same(h, st_fe[i].mul)) return -1;
        bc_fe_copy(h, g);
        k->mul(h, f, h);                                 /* out == second */
        if (!same(h, st_fe[i].mul)) return -1;
        bc_fe_copy(h, f);
        k->mul(h, h, h);                                 /* all the same */
        if (!same(h, st_fe[i].sq)) return -1;
        k->sq(h, f);
        if (!same(h, st_fe[i].sq)) return -2;
        bc_fe_copy(h, f);
        k->sq(h, h);
        if (!same(h, st_fe[i].sq)) return -2;
        k->mul121666(h, f);
        if (!same(h, st_fe[i].m121666)) return -3;
        bc_fe_copy(h, f);
        k->mul121666(h, h);
        if (!same(h, st_fe[i].m121666)) return -3;
        k->add(h, f, g);
        if (!same(h, st_fe[i].add)) return -4;
        bc_fe_copy(h, g);
        k->add(h, f, h);
        if (!same(h, st_fe[i].add)) return -4;
        k->sub(h, f, g);
        if (!same(h, st_fe[i].sub)) return -5;
        bc_fe_copy(h, f);
        k->sub(h, h, g);
        if (!same(h, st_fe[i].sub)) return -5;
        bc_fe_copy(h, g);
        k->sub(h, f, h);
        if (!same(h, st_fe[i].sub)) return -5;
    }
    return 0;
}

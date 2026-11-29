/* bc_bignum.c - limb arithmetic and Montgomery exponentiation (C reference).
 *
 * 3072-bit numbers on a machine built for 16-bit samples: SRP-6a wants a
 * full-size modexp, and this is where a 68k sweats for it. The heavy
 * lifting sits in mont_mul, so the dispatcher can swap in asm or a
 * coprocessor while the rest of this file stays plain C. */
#include <string.h>
#include "bc_bignum.h"

#define BC_BN_HW_STEP 8   /* exponent bytes per coprocessor call */

/* Montgomery multiplication, word-serial (CIOS style): for each word of b,
 * multiply-accumulate a, then fold in q*m so the low word drops out and the
 * whole thing shifts down one limb. Ends with one conditional subtract. */
void bc_mont_mul_c(uint32_t *out, const uint32_t *a, const uint32_t *b,
                   const uint32_t *m, uint32_t m0inv, size_t nw)
{
    uint32_t t[BC_BN_MAXW + 2];
    size_t i, j;

    for (i = 0; i < nw + 2; i++)
        t[i] = 0;
    for (i = 0; i < nw; i++) {
        uint64_t c = 0, s;
        uint32_t q;
        for (j = 0; j < nw; j++) {
            s = (uint64_t)t[j] + (uint64_t)a[j] * b[i] + c;
            t[j] = (uint32_t)s;
            c = s >> 32;
        }
        s = (uint64_t)t[nw] + c;
        t[nw] = (uint32_t)s;
        t[nw + 1] = (uint32_t)(s >> 32);

        q = t[0] * m0inv;
        s = (uint64_t)t[0] + (uint64_t)q * m[0];
        c = s >> 32;
        for (j = 1; j < nw; j++) {
            s = (uint64_t)t[j] + (uint64_t)q * m[j] + c;
            t[j - 1] = (uint32_t)s;
            c = s >> 32;
        }
        s = (uint64_t)t[nw] + c;
        t[nw - 1] = (uint32_t)s;
        t[nw] = t[nw + 1] + (uint32_t)(s >> 32);
    }
    /* t < 2m: subtract m once if t >= m, and we are home */
    if (t[nw] || bc_bn_cmp(t, m, nw) >= 0)
        bc_bn_sub(t, m, nw);
    memcpy(out, t, nw * 4);
}

/* C twin of the squaring kernels */
void bc_mont_sqr_c(uint32_t *out, const uint32_t *a,
                   const uint32_t *m, uint32_t m0inv, size_t nw)
{
    bc_mont_mul_c(out, a, a, m, m0inv, nw);
}

/* big-endian bytes into little-endian limbs; extra high bytes are cut off */
void bc_bn_from_be(uint32_t *x, size_t nw, const uint8_t *b, size_t len)
{
    size_t i;
    for (i = 0; i < nw; i++)
        x[i] = 0;
    for (i = 0; i < len && i < 4 * nw; i++)
        x[i / 4] |= (uint32_t)b[len - 1 - i] << (8 * (i % 4));
}

void bc_bn_to_be(uint8_t *b, const uint32_t *x, size_t nw)
{
    size_t i;
    for (i = 0; i < nw; i++)
        bc_put_be32(b + 4 * (nw - 1 - i), x[i]);
}

size_t bc_bn_to_be_natural(uint8_t *b, const uint32_t *x, size_t nw)
{
    uint8_t tmp[4 * BC_BN_MAXW];
    size_t skip = 0, n = 4 * nw;
    bc_bn_to_be(tmp, x, nw);
    while (skip < n && tmp[skip] == 0)
        skip++;
    memcpy(b, tmp + skip, n - skip);
    return n - skip;
}

int bc_bn_cmp(const uint32_t *a, const uint32_t *b, size_t nw)
{
    while (nw--) {
        if (a[nw] != b[nw])
            return a[nw] > b[nw] ? 1 : -1;
    }
    return 0;
}

bc_bool bc_bn_is_zero(const uint32_t *a, size_t nw)
{
    uint32_t acc = 0;
    while (nw--)
        acc |= a[nw];
    return acc == 0;
}

uint32_t bc_bn_sub(uint32_t *a, const uint32_t *b, size_t nw)
{
    uint32_t borrow = 0;
    size_t i;
    for (i = 0; i < nw; i++) {
        uint64_t d = (uint64_t)a[i] - b[i] - borrow;
        a[i] = (uint32_t)d;
        borrow = (uint32_t)(d >> 32) & 1;
    }
    return borrow;
}

uint32_t bc_bn_add(uint32_t *a, const uint32_t *b, size_t nw)
{
    uint64_t c = 0;
    size_t i;
    for (i = 0; i < nw; i++) {
        c += (uint64_t)a[i] + b[i];
        a[i] = (uint32_t)c;
        c >>= 32;
    }
    return (uint32_t)c;
}

/* schoolbook multiply, nothing clever: the SRP exponent u * x is small */
void bc_bn_mul(uint32_t *out, const uint32_t *a, size_t na,
               const uint32_t *b, size_t nb)
{
    size_t i, j;
    for (i = 0; i < na + nb; i++)
        out[i] = 0;
    for (i = 0; i < na; i++) {
        uint64_t c = 0;
        for (j = 0; j < nb; j++) {
            c += (uint64_t)out[i + j] + (uint64_t)a[i] * b[j];
            out[i + j] = (uint32_t)c;
            c >>= 32;
        }
        out[i + nb] = (uint32_t)c;
    }
}

/* the squaring kernel if there is a faster one, else a product */
static void sqr_mont(const bc_kernels *k, uint32_t *out, const uint32_t *a,
                     const uint32_t *m, uint32_t m0inv, size_t nw)
{
    if (k->mont_sqr)
        k->mont_sqr(out, a, m, m0inv, nw);
    else
        k->mont_mul(out, a, a, m, m0inv, nw);
}

void bc_bn_modexp_mont(const bc_kernels *k, uint32_t *out_m, const uint32_t *base_m,
                       const uint8_t *e, size_t e_len, const uint32_t *m,
                       uint32_t m0inv, const uint32_t *one_m, size_t nw,
                       uint32_t *table, bc_bn_progress progress, void *pctx)
{
    /* Modexp with a fixed 4-bit window: four squarings and one table
     * multiply per nibble, MSB first. A coprocessor, if present, builds the
     * table itself and runs BC_BN_HW_STEP exponent bytes per call. */
    uint32_t acc[BC_BN_MAXW];
    size_t i;
    int half, s;

    if (k->modexp_hw) {    /* in steps, so that progress keeps coming */
        const bc_modexp_hw *hw = k->modexp_hw;
        hw->table(hw->ctx, table, base_m, one_m, m, m0inv, nw);
        memcpy(acc, one_m, nw * 4);
        for (i = 0; i < e_len; i += BC_BN_HW_STEP) {
            size_t n = e_len - i < BC_BN_HW_STEP ? e_len - i : BC_BN_HW_STEP;
            hw->run(hw->ctx, acc, table, e + i, n, m, m0inv, nw);
            if (progress)
                progress(pctx, i + n, e_len);
        }
        memcpy(out_m, acc, nw * 4);
        return;
    }
    /* table[i] = base^i, fixed 4-bit window: the same work for every
     * exponent of the same length, no key bits leaking through timing. */
    memcpy(table, one_m, nw * 4);
    memcpy(table + nw, base_m, nw * 4);
    for (i = 2; i < 16; i++)
        k->mont_mul(table + i * nw, table + (i - 1) * nw, base_m, m, m0inv, nw);

    memcpy(acc, one_m, nw * 4);
    for (i = 0; i < e_len; i++) {
        for (half = 0; half < 2; half++) {
            unsigned nib = half ? (e[i] & 15u) : (e[i] >> 4);
            for (s = 0; s < 4; s++)
                sqr_mont(k, acc, acc, m, m0inv, nw);
            k->mont_mul(acc, acc, table + nib * nw, m, m0inv, nw);
        }
        if (progress)
            progress(pctx, i + 1, e_len);
    }
    memcpy(out_m, acc, nw * 4);
}

/* Two tables of four teeth each, 64 bits apart: bit i of the exponent sits
 * in tooth (i % 256) / 64 of table i / 256, so one squaring serves up to
 * eight bits. The same work for every exponent of the same length; index 0
 * multiplies by one. */
void bc_bn_comb_mont(const bc_kernels *k, uint32_t *out_m, const uint32_t *comb,
                     const uint8_t *e, size_t e_len, const uint32_t *m,
                     uint32_t m0inv, const uint32_t *one_m, size_t nw,
                     bc_bn_progress progress, void *pctx)
{
    uint32_t acc[BC_BN_MAXW];
    const uint32_t *pick[2][16];
    int bit, t, i, tables = e_len > 32 ? 2 : 1;

    for (t = 0; t < tables; t++) {
        pick[t][0] = one_m;
        for (i = 1; i < 16; i++)
            pick[t][i] = comb + (size_t)(15 * t + i - 1) * nw;
    }
    memcpy(acc, one_m, nw * 4);
    for (bit = 63; bit >= 0; bit--) {
        sqr_mont(k, acc, acc, m, m0inv, nw);
        for (t = 0; t < tables; t++) {
            unsigned ix = 0;
            for (i = 0; i < 4; i++) {
                int b = 256 * t + 64 * i + bit;
                ix |= ((e[e_len - 1 - (size_t)(b >> 3)] >> (b & 7)) & 1u) << i;
            }
            k->mont_mul(acc, acc, pick[t][ix], m, m0inv, nw);
        }
        if (progress && (bit & 1) == 0)
            progress(pctx, (size_t)(64 - bit), 64);
    }
    memcpy(out_m, acc, nw * 4);
}

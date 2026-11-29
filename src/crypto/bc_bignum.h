/* bc_bignum.h - fixed-size big integers for SRP: little-endian 32-bit limbs,
 * Montgomery arithmetic through the selected mont_mul kernel.
 *
 * No malloc, no variable sizes: everything fits in BC_BN_MAXW limbs on the
 * stack, the way a demo allocates its buffers up front. */
#ifndef BC_BIGNUM_H
#define BC_BIGNUM_H

#include "bc_dispatch.h"

#define BC_BN_MAXW 96    /* 3072 bits */

/* C reference kernel: out = a*b/R mod m (R = 2^(32*nw)); out may alias a/b. */
void bc_mont_mul_c(uint32_t *out, const uint32_t *a, const uint32_t *b,
                   const uint32_t *m, uint32_t m0inv, size_t nw);

/* 16-bit-limb variant (only 32-bit products), for the 68060. */
void bc_mont_mul_n(uint32_t *out, const uint32_t *a, const uint32_t *b,
                   const uint32_t *m, uint32_t m0inv, size_t nw);

/* Square, out = a*a/R mod m: the C twin of the assembler kernels. */
void bc_mont_sqr_c(uint32_t *out, const uint32_t *a,
                   const uint32_t *m, uint32_t m0inv, size_t nw);

void bc_bn_from_be(uint32_t *x, size_t nw, const uint8_t *b, size_t len);
/* Exactly 4*nw bytes, big-endian, left-padded. */
void bc_bn_to_be(uint8_t *b, const uint32_t *x, size_t nw);
/* Big-endian without leading zero bytes; returns the length (0 for 0). */
size_t bc_bn_to_be_natural(uint8_t *b, const uint32_t *x, size_t nw);
int bc_bn_cmp(const uint32_t *a, const uint32_t *b, size_t nw);
bc_bool bc_bn_is_zero(const uint32_t *a, size_t nw);
/* a -= b, returns the borrow. */
uint32_t bc_bn_sub(uint32_t *a, const uint32_t *b, size_t nw);
/* a += b, returns the carry. */
uint32_t bc_bn_add(uint32_t *a, const uint32_t *b, size_t nw);
/* out[0..na+nb-1] = a * b (plain product, for the SRP exponent). */
void bc_bn_mul(uint32_t *out, const uint32_t *a, size_t na,
               const uint32_t *b, size_t nb);

/* Modular exponentiation in Montgomery form: out_m = base_m^e, with the
 * exponent big-endian. table must hold 16*nw limbs. progress(ctx, done,
 * total) is called once per exponent byte when given. */
typedef void (*bc_bn_progress)(void *ctx, size_t done, size_t total);
void bc_bn_modexp_mont(const bc_kernels *k, uint32_t *out_m, const uint32_t *base_m,
                       const uint8_t *e, size_t e_len, const uint32_t *m,
                       uint32_t m0inv, const uint32_t *one_m, size_t nw,
                       uint32_t *table, bc_bn_progress progress, void *pctx);

/* The same for one fixed base: comb holds one table of 15 numbers for a
 * 32-byte exponent, two for a 64-byte one (layout: bc_srp_comb.h); other
 * lengths are not for this. Needs 64 squarings and 64 products per table
 * instead of one squaring per bit. */
void bc_bn_comb_mont(const bc_kernels *k, uint32_t *out_m, const uint32_t *comb,
                     const uint8_t *e, size_t e_len, const uint32_t *m,
                     uint32_t m0inv, const uint32_t *one_m, size_t nw,
                     bc_bn_progress progress, void *pctx);

#endif

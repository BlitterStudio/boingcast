/* bc_fe25519.h - the field GF(2^255 - 19) for the 68k: eight 32-bit limbs.
 *
 * orlp's code keeps ten signed limbs of 25 and 26 bits, the right shape for
 * a compiler without a carry flag. A 68k has one, so here a number is eight
 * full longwords, least significant first, and multiply and square are
 * kernels picked per CPU at start (bc_dispatch.c), as in the AEAD.
 *
 * Every value below 2^256 is allowed as input and may come out again
 * (2^256 = 38 mod p folds the carries); bc_fe_tobytes does the one full
 * reduction. Outputs may alias inputs. All of it is constant flow: no
 * branch and no table index depends on a value.
 *
 * Used by bc_curve25519.c, which compiles orlp's curve code on top of it.
 */
#ifndef BC_FE25519_H
#define BC_FE25519_H

#include "bc_dispatch.h"

typedef uint32_t bc_fe[8];

/* The hot operations. add and sub never multiply, so one assembler version
 * serves every CPU. */
typedef struct bc_fe_kernels {
    bc_target t;
    void (*mul)(uint32_t *h, const uint32_t *f, const uint32_t *g);
    void (*sq)(uint32_t *h, const uint32_t *f);
    void (*mul121666)(uint32_t *h, const uint32_t *f);
    void (*add)(uint32_t *h, const uint32_t *f, const uint32_t *g);
    void (*sub)(uint32_t *h, const uint32_t *f, const uint32_t *g);
} bc_fe_kernels;

/* The set in use; bc_fe_kernels_n until bc_kernels_select has chosen. */
extern bc_fe_kernels bc_fe_k;

/* The C twins: _c with 64-bit products, _n with 32-bit products only (the
 * 68060 traps on the 64-bit mulu.l). */
extern const bc_fe_kernels bc_fe_kernels_c, bc_fe_kernels_n;

/* 0 if the set gives the known answers, also with aliased arguments. */
int bc_fe_selftest(const bc_fe_kernels *k);

void bc_fe_0(uint32_t *h);
void bc_fe_1(uint32_t *h);
void bc_fe_copy(uint32_t *h, const uint32_t *f);
void bc_fe_cmov(uint32_t *f, const uint32_t *g, unsigned int b);    /* b is 0 or 1 */
void bc_fe_cswap(uint32_t *f, uint32_t *g, unsigned int b);
void bc_fe_frombytes(uint32_t *h, const uint8_t *s);        /* bit 255 ignored */
void bc_fe_tobytes(uint8_t *s, const uint32_t *f);          /* fully reduced */
int bc_fe_isnegative(const uint32_t *f);
int bc_fe_isnonzero(const uint32_t *f);
void bc_fe_neg(uint32_t *h, const uint32_t *f);
void bc_fe_sq2(uint32_t *h, const uint32_t *f);             /* 2 f^2 */
void bc_fe_invert(uint32_t *out, const uint32_t *z);
void bc_fe_pow22523(uint32_t *out, const uint32_t *z);      /* z^(2^252 - 3) */

#endif

/* test_srp.c - the heavy lifting of pairing: Montgomery multiply (3072 bits,
 * 96 words) and the SRP-6a client against Python. The 68020 asm variant gets
 * the same treatment on the Amiga. */
#include <stdlib.h>
#include "bc_test.h"
#include "../src/crypto/bc_srp.h"
#include "../src/crypto/bc_srp_group.h"
#include "vectors_srp.h"

#define N(a) (int)(sizeof(a) / sizeof((a)[0]))

/* counts progress callbacks, so we know the long exponentiation reports in */
static size_t calls;
static void progress(void *ctx, size_t done, size_t total)
{
    (void)ctx; (void)total;
    if (done) calls++;
}

#ifdef BC_AMIGA
void bc_mont_mul_020(uint32_t *, const uint32_t *, const uint32_t *, const uint32_t *, uint32_t, size_t);
#endif

/* one Montgomery multiply against the vectors, also with out aliasing a */
static int mont_variant_ok(void (*f)(uint32_t *, const uint32_t *, const uint32_t *, const uint32_t *, uint32_t, size_t))
{
    static uint32_t out[96], alias[96];
    int i, ok = 1;
    for (i = 0; i < N(mm_cases); i++) {
        f(out, mm_cases[i].x, mm_cases[i].y, bc_srp_N, BC_SRP_M0INV, 96);
        if (memcmp(out, mm_cases[i].z, sizeof out)) ok = 0;
        memcpy(alias, mm_cases[i].x, sizeof alias);              /* out == a */
        f(alias, alias, mm_cases[i].y, bc_srp_N, BC_SRP_M0INV, 96);
        if (memcmp(alias, mm_cases[i].z, sizeof alias)) ok = 0;
    }
    return ok;
}

int main(void)
{
    static bc_kernels k;
    static uint32_t out[96];
    bc_srp *s = (bc_srp *)malloc(sizeof *s);
    int i, ok;

    BC_CHECK(bc_kernels_select(&k, BC_T_COUNT) == 0);
    BC_CHECK(s != NULL);
    if (!s)
        return bc_test_done();
    for (ok = 1, i = 0; i < N(mm_cases); i++) {
        k.mont_mul(out, mm_cases[i].x, mm_cases[i].y, bc_srp_N, BC_SRP_M0INV, 96);
        if (memcmp(out, mm_cases[i].z, sizeof out)) ok = 0;
    }
    BC_CHECK(ok);
    BC_CHECK(mont_variant_ok(bc_mont_mul_c));
    BC_CHECK(mont_variant_ok(bc_mont_mul_n));
#ifdef BC_AMIGA
    BC_CHECK(mont_variant_ok(bc_mont_mul_020));
#endif

    for (i = 0; i < N(sr_cases); i++) {
        memset(s, 0, sizeof *s);
        s->progress = progress;
        bc_srp_start(s, &k, sr_cases[i].a);
        BC_CHECK(s->A_len == (size_t)sr_cases[i].A_len &&
                 memcmp(s->A, sr_cases[i].A, s->A_len) == 0);
        BC_CHECK(bc_srp_process(s, sr_cases[i].pw, sr_cases[i].salt, 16,
                                sr_cases[i].B, (size_t)sr_cases[i].B_len) == 0);
        BC_CHECK_MEM(s->K, sr_cases[i].K, 64);
        BC_CHECK_MEM(s->M1, sr_cases[i].M1, 64);
        BC_CHECK(bc_srp_verify(s, sr_cases[i].M2) == 0);
    }
    BC_CHECK(calls > 0);
    {   /* B = 0 and B = N are refused */
        static uint8_t z[384];
        BC_CHECK(bc_srp_process(s, "3939", sr_cases[0].salt, 16, z, 384) == -1);
        bc_bn_to_be(z, bc_srp_N, 96);
        BC_CHECK(bc_srp_process(s, "3939", sr_cases[0].salt, 16, z, 384) == -1);
    }
    bc_srp_clear(s);
    free(s);
    return bc_test_done();
}

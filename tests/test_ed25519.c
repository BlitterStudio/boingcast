/* test_ed25519.c - Ed25519 taken apart step by step, to find which part goes
 * wrong on a given compiler/CPU: hash, base-point multiply, scalar reduce,
 * muladd, sign, verify. The numbered checks point straight at the culprit.
 * Expected values from pyca/cryptography and Python ints.
 *
 * Then the 68k field (bc_fe25519): every kernel set against the 64-bit C
 * twin, limb for limb, and the curve code on top of it against orlp's. */
#include "bc_test.h"
#include "../src/crypto/bc_hash.h"
#include "../third_party/ed25519/src/ed25519.h"
#include "../third_party/ed25519/src/ge.h"
#include "../third_party/ed25519/src/sc.h"
#include "../third_party/ed25519/src/fe.h"
#include "../third_party/ed25519/src/x25519_raw.h"
#include "../src/crypto/bc_fe25519.h"
#include "../src/crypto/bc_curve25519.h"
#include "vectors_edsteps.h"

#ifdef BC_AMIGA
void bc_fe_mul_020(uint32_t *, const uint32_t *, const uint32_t *);
void bc_fe_sq_020(uint32_t *, const uint32_t *);
void bc_fe_mul121666_020(uint32_t *, const uint32_t *);
void bc_fe_mul_060(uint32_t *, const uint32_t *, const uint32_t *);
void bc_fe_sq_060(uint32_t *, const uint32_t *);
void bc_fe_mul121666_060(uint32_t *, const uint32_t *);
void bc_fe_add(uint32_t *, const uint32_t *, const uint32_t *);
void bc_fe_sub(uint32_t *, const uint32_t *, const uint32_t *);
static const bc_fe_kernels fe_020 = { BC_T_020, bc_fe_mul_020, bc_fe_sq_020, bc_fe_mul121666_020, bc_fe_add, bc_fe_sub };
static const bc_fe_kernels fe_060 = { BC_T_060, bc_fe_mul_060, bc_fe_sq_060, bc_fe_mul121666_060, bc_fe_add, bc_fe_sub };
#endif

static uint32_t seed = 2463534242UL;
static uint32_t rnd(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

#define EDGES 14
/* 0, 1, 2, 19, 37, 38, p-1, p, p+1, 2p-1, 2p, 2^256-1, 2^255 and a number of
 * full and empty limbs; from EDGES on random ones, every fourth with limbs
 * of only zeros and ones */
static void operand(uint32_t *f, int n)
{
    static const uint32_t low[EDGES] = { 0, 1, 2, 19, 37, 38, 0xFFFFFFECUL, 0xFFFFFFEDUL, 0xFFFFFFEEUL,
        0xFFFFFFD9UL, 0xFFFFFFDAUL, 0xFFFFFFFFUL, 0, 0xFFFFFFFFUL };
    int i;
    for (i = 0; i < 8; i++) {
        if (n >= EDGES) {
            f[i] = rnd();
            if ((n & 3) == 0) f[i] = (f[i] & 0x100) ? 0xFFFFFFFFUL : 0;
        } else if (n == 12) f[i] = i == 7 ? 0x80000000UL : 0;
        else if (n == 13) f[i] = (i & 1) ? 0 : 0xFFFFFFFFUL;
        else f[i] = i == 0 ? low[n] : n < 6 ? 0 : (n < 9 && i == 7) ? 0x7FFFFFFFUL : 0xFFFFFFFFUL;
    }
}

/* one set against bc_fe_kernels_c over all pairs of edge values and some
 * random ones, every way of aliasing */
static int fe_same(const bc_fe_kernels *k, int rounds)
{
    const bc_fe_kernels *c = &bc_fe_kernels_c;
    bc_fe f, g, w, h;
    int i, j, ok = 1;
    for (i = 0; i < EDGES + rounds; i++)
        for (j = 0; j < (i < EDGES ? EDGES : 4); j++) {
            operand(f, i);
            operand(g, i < EDGES ? j : EDGES + j);
#define SAME if (memcmp(h, w, sizeof h)) ok = 0
            c->mul(w, f, g);
            k->mul(h, f, g); SAME;
            bc_fe_copy(h, f); k->mul(h, h, g); SAME;
            bc_fe_copy(h, g); k->mul(h, f, h); SAME;
            c->add(w, f, g);
            k->add(h, f, g); SAME;
            bc_fe_copy(h, f); k->add(h, h, g); SAME;
            bc_fe_copy(h, g); k->add(h, f, h); SAME;
            c->sub(w, f, g);
            k->sub(h, f, g); SAME;
            bc_fe_copy(h, f); k->sub(h, h, g); SAME;
            bc_fe_copy(h, g); k->sub(h, f, h); SAME;
            if (j) continue;
            c->sq(w, f);
            k->sq(h, f); SAME;
            bc_fe_copy(h, f); k->sq(h, h); SAME;
            k->mul(h, f, f); SAME;
            bc_fe_copy(h, f); k->mul(h, h, h); SAME;
            c->mul121666(w, f);
            k->mul121666(h, f); SAME;
            bc_fe_copy(h, f); k->mul121666(h, h); SAME;
            c->add(w, f, f);
            bc_fe_copy(h, f); k->add(h, h, h); SAME;
            c->sub(w, f, f);
            bc_fe_copy(h, f); k->sub(h, h, h); SAME;
#undef SAME
        }
    return ok;
}

/* the 64-bit C twin itself against orlp's ten-limb field */
static int fe_orlp(int rounds)
{
    bc_fe f, g, h;
    fe of, og, oh;
    uint8_t a[32], b[32], x[32], y[32];
    int i, ok = 1;
    for (i = 0; i < EDGES + rounds; i++) {
        operand(f, i);
        operand(g, i < EDGES ? EDGES - 1 - i : i + 1);
        bc_fe_tobytes(a, f);
        bc_fe_tobytes(b, g);
        fe_frombytes(of, a);
        fe_frombytes(og, b);
#define SAME bc_fe_tobytes(x, h); fe_tobytes(y, oh); if (memcmp(x, y, 32)) ok = 0
        bc_fe_kernels_c.mul(h, f, g); fe_mul(oh, of, og); SAME;
        bc_fe_kernels_c.sq(h, f); fe_sq(oh, of); SAME;
        bc_fe_kernels_c.mul121666(h, f); fe_mul121666(oh, of); SAME;
        bc_fe_kernels_c.add(h, f, g); fe_add(oh, of, og); SAME;
        bc_fe_kernels_c.sub(h, f, g); fe_sub(oh, of, og); SAME;
        bc_fe_neg(h, f); fe_neg(oh, of); SAME;
        bc_fe_sq2(h, f); fe_sq2(oh, of); SAME;
        if (bc_fe_isnegative(f) != !!fe_isnegative(of) || !bc_fe_isnonzero(f) != !fe_isnonzero(of)) ok = 0;
        bc_fe_frombytes(h, a); fe_copy(oh, of); SAME;
        if (i < EDGES + 4) {
            bc_fe_invert(h, f); fe_invert(oh, of); SAME;
            bc_fe_copy(h, f); bc_fe_invert(h, h); SAME;
            bc_fe_pow22523(h, f); fe_pow22523(oh, of); SAME;
            bc_fe_copy(h, f); bc_fe_pow22523(h, h); SAME;
        }
#undef SAME
    }
    return ok;
}

/* whole curve operations with the set in use, against orlp's code */
static int curves(int rounds)
{
    uint8_t s[32], u[32], a[32], b[32], pa[64], pb[64], ga[64], gb[64], m[50];
    int i, j, ok = 1;
    for (i = 0; i < rounds; i++) {
        for (j = 0; j < 32; j++) { s[j] = (uint8_t)rnd(); u[j] = (uint8_t)rnd(); }
        for (j = 0; j < 50; j++) m[j] = (uint8_t)rnd();
        if (i == 1) memset(s, 0xFF, 32);
        if (i == 1) memset(u, 0xFF, 32);          /* above p, top bit set */
        x25519_scalarmult(a, s, u);
        bc32_x25519_scalarmult(b, s, u);
        if (memcmp(a, b, 32)) ok = 0;
        x25519_base(a, s);
        bc32_x25519_base(b, s);
        if (memcmp(a, b, 32)) ok = 0;
        ed25519_create_keypair(a, pa, s);
        bc32_ed25519_create_keypair(b, pb, s);
        if (memcmp(a, b, 32) || memcmp(pa, pb, 64)) ok = 0;
        ed25519_sign(ga, m, 50, a, pa);
        bc32_ed25519_sign(gb, m, 50, b, pb);
        if (memcmp(ga, gb, 64)) ok = 0;
        if (bc32_ed25519_verify(gb, m, 50, b) != 1) ok = 0;
        m[7] ^= 4;
        if (bc32_ed25519_verify(gb, m, 50, b) != 0) ok = 0;
        m[7] ^= 4;
        gb[40] ^= 1;
        if (bc32_ed25519_verify(gb, m, 50, b) != 0) ok = 0;
    }
    return ok;
}

static void field_tests(void)
{
    bc_kernels k;
    BC_CHECK(fe_orlp(40));
    BC_CHECK(fe_same(&bc_fe_kernels_n, 60));
    BC_CHECK(bc_fe_selftest(&bc_fe_kernels_c) == 0);
    BC_CHECK(bc_fe_selftest(&bc_fe_kernels_n) == 0);
    BC_CHECK(curves(2));                       /* the narrow C set, before any choice */
#ifdef BC_AMIGA
    {
        bc_target cpu = bc_cpu_detect();
        BC_CHECK(fe_same(&fe_060, 400));
        BC_CHECK(bc_fe_selftest(&fe_060) == 0);
        bc_fe_k = fe_060;
        BC_CHECK(curves(3));
        if (cpu != BC_T_060 && cpu != BC_T_060NOFPU) {   /* 64-bit mulu.l */
            BC_CHECK(fe_same(&fe_020, 400));
            BC_CHECK(bc_fe_selftest(&fe_020) == 0);
            bc_fe_k = fe_020;
            BC_CHECK(curves(3));
        }
    }
#endif
    bc_fe_k = bc_fe_kernels_c;
    BC_CHECK(curves(2));
    {   /* a set that miscalculates does not pass */
        bc_fe_kernels bad = bc_fe_kernels_c;
        bad.sub = bad.add;
        BC_CHECK(bc_fe_selftest(&bad) != 0);
    }
    BC_CHECK(bc_kernels_select(&k, BC_T_060) == 0 && bc_fe_k.t == BC_T_060);
#ifdef BC_AMIGA
    BC_CHECK(bc_fe_k.mul == bc_fe_mul_060 || bc_fe_k.mul == bc_fe_kernels_n.mul);
#endif
    BC_CHECK(bc_kernels_select(&k, BC_T_COUNT) == 0 && k.chosen[4] == bc_fe_k.t);
    BC_CHECK(curves(2));
#ifdef BC_AMIGA
    {   /* a set that passes nothing but still sits in bc_fe_k: the start
         * check moves on to a working set instead of failing (the curves
         * run on bc_fe_k on the 68k only; the PC keeps orlp's own field) */
        bc_fe_kernels bad = bc_fe_kernels_c;
        bad.sub = bad.add;
        bc_fe_k = bad;
        BC_CHECK(bc_hash_selftest() == -2);
        BC_CHECK(bc_curve_recheck(&k) == 0 && bc_fe_k.sub != bad.sub && k.chosen[4] == bc_fe_k.t);
        BC_CHECK(curves(2));
    }
#endif
    {
        const char *what = "x";
        BC_CHECK(bc_crypto_start(&k, BC_T_COUNT, &what) == 0 && what == NULL);
        BC_CHECK(curves(2));
    }
}

int main(void)
{
    uint8_t h[64], a[32], pub[32], big[64], out[32], sig[64], priv[64];
    ge_p3 A;
    static const uint8_t msg[9] = { 'B', 'o', 'i', 'n', 'g', 'C', 'a', 's', 't' };

    bc_sha512(es_seed, 32, h);
    BC_CHECK_MEM(h, es_hash, 64);                       /* 1 SHA-512 */
    memcpy(a, h, 32);
    a[0] &= 248; a[31] &= 63; a[31] |= 64;
    BC_CHECK_MEM(a, es_scalar, 32);                     /* 2 clamp */
    ge_scalarmult_base(&A, a);
    ge_p3_tobytes(pub, &A);
    BC_CHECK_MEM(pub, es_pub, 32);                      /* 3 base-point multiply */
    memcpy(big, es_big, 64);
    sc_reduce(big);
    BC_CHECK_MEM(big, es_red, 32);                      /* 4 scalar reduce */
    sc_muladd(out, es_x, es_y, es_z);
    BC_CHECK_MEM(out, es_mad, 32);                      /* 5 scalar muladd */
    ed25519_create_keypair(pub, priv, es_seed);
    BC_CHECK_MEM(pub, es_pub, 32);                      /* 6 keypair */
    ed25519_sign(sig, msg, 9, pub, priv);
    BC_CHECK_MEM(sig, es_sig, 32);                      /* 7 signature R */
    BC_CHECK_MEM(sig + 32, es_sig + 32, 32);            /* 8 signature S */
    BC_CHECK(ed25519_verify(es_sig, msg, 9, es_pub) == 1);       /* 9 verify good */
    sig[0] ^= 1;
    BC_CHECK(ed25519_verify(sig, msg, 9, es_pub) == 0);          /* 10 verify bad */
    field_tests();
    return bc_test_done();
}

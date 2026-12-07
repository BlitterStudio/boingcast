/* bc_dispatch.c - pick the fastest correct kernel variant for this CPU.
 *
 * The talent show of BoingCast: every kernel auditions at startup. First
 * it has to get a known vector right (wrong answers go home at once), then
 * it races the stopwatch, and the fastest survivor gets the job.
 *
 * It all began with only the C reference; assembler and FPU variants
 * are added to the candidate lists below. Each candidate must reproduce a
 * known vector before it can be chosen.
 */
#include <string.h>
#include "bc_dispatch.h"
#include "bc_crypto_ref.h"
#include "../audio/bc_alac.h"
#include "bc_selftest_vec.h"
#include "bc_bignum.h"
#include "bc_srp_group.h"
#include "bc_fe25519.h"
#include "bc_hash.h"

/* BC_AMIGA is set by the Makefile for AmigaOS builds. AttnFlags is read
 * straight from ExecBase (offset 0x128, via the pointer at address 4) so
 * this file needs no NDK. Old school. */
#ifdef BC_AMIGA
#define ATTNFLAGS (*(volatile uint16_t *)(*(volatile uint32_t *)4UL + 0x128UL))
#endif

/* Map AttnFlags to a target, newest CPU bit first (an 080 or 060 also
 * sets the lower bits). */
bc_target bc_cpu_detect(void)
{
#ifdef BC_AMIGA
    uint16_t f = ATTNFLAGS;
    if (f & (1U << 10)) return BC_T_080;       /* AFF_68080 */
    if (f & (1U << 7))                         /* AFF_68060 */
        return (f & (1U << 4)) ? BC_T_060 : BC_T_060NOFPU;   /* AFF_68881 */
    if (f & (1U << 3)) return BC_T_040;        /* AFF_68040 */
    if (f & (1U << 1)) return BC_T_020;        /* AFF_68020 */
    return BC_T_C;
#else
    return BC_T_C;
#endif
}

typedef struct cand_chacha { bc_target t; void (*f)(uint8_t *, const uint32_t *, const uint8_t *, uint32_t, size_t); } cand_chacha;
typedef struct cand_poly { bc_target t; void (*f)(uint32_t *, const uint32_t *, const uint8_t *, size_t, uint32_t); } cand_poly;

#ifdef BC_AMIGA
void bc_chacha20_blocks_020(uint8_t *, const uint32_t *, const uint8_t *, uint32_t, size_t);
void bc_chacha20_blocks_040(uint8_t *, const uint32_t *, const uint8_t *, uint32_t, size_t);
static const cand_chacha chachas[] = {
    { BC_T_C, bc_chacha20_blocks_c },
    { BC_T_020, bc_chacha20_blocks_020 },
    { BC_T_040, bc_chacha20_blocks_040 }
};
#else
static const cand_chacha chachas[] = { { BC_T_C, bc_chacha20_blocks_c } };
#endif

static uint64_t (*clk)(void *);
static void *clk_ctx;
void bc_dispatch_set_clock(uint64_t (*now_us)(void *), void *ctx) { clk = now_us; clk_ctx = ctx; }

/* microseconds for 32 blocks, best of three; ~0 without a clock */
static uint64_t time_chacha(void (*f)(uint8_t *, const uint32_t *, const uint8_t *, uint32_t, size_t))
{
    static uint8_t buf[64 * 32];
    static const uint32_t key[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    static const uint8_t nonce[12] = { 0 };
    uint64_t t0, best = ~(uint64_t)0;
    int r;
    if (!clk) return best;
    for (r = 0; r < 3; r++) {
        t0 = clk(clk_ctx);
        f(buf, key, nonce, 0, 32);
        t0 = clk(clk_ctx) - t0;
        if (t0 < best) best = t0;
    }
    return best;
}
#ifdef BC_AMIGA
void bc_poly1305_blocks_020(uint32_t *, const uint32_t *, const uint8_t *, size_t, uint32_t);
#endif
static const cand_poly polys[] = {
    { BC_T_C, bc_poly1305_blocks_c },
    { BC_T_060, bc_poly1305_blocks_n },      /* 32-bit products only */
#ifdef BC_AMIGA
    { BC_T_020, bc_poly1305_blocks_020 },   /* mulu.l 64: never on a 68060 (it traps) */
#endif
};
typedef struct cand_mont { bc_target t; void (*f)(uint32_t *, const uint32_t *, const uint32_t *, const uint32_t *, uint32_t, size_t); } cand_mont;
#ifdef BC_AMIGA
void bc_mont_mul_020(uint32_t *, const uint32_t *, const uint32_t *, const uint32_t *, uint32_t, size_t);
void bc_mont_mulc_020(uint32_t *, const uint32_t *, const uint32_t *, const uint32_t *, uint32_t, size_t);
void bc_mont_mulc_060(uint32_t *, const uint32_t *, const uint32_t *, const uint32_t *, uint32_t, size_t);
void bc_mont_sqr_020(uint32_t *, const uint32_t *, const uint32_t *, uint32_t, size_t);
void bc_mont_sqr_060(uint32_t *, const uint32_t *, const uint32_t *, uint32_t, size_t);
#endif
static const cand_mont monts[] = {
    { BC_T_C, bc_mont_mul_c },
    { BC_T_060, bc_mont_mul_n },              /* 32-bit products only */
#ifdef BC_AMIGA
    { BC_T_020, bc_mont_mul_020 },           /* mulu.l 64: never on a 68060 */
    { BC_T_020, bc_mont_mulc_020 },
    { BC_T_060, bc_mont_mulc_060 },
#endif
};
/* Squares. mont_mul(a, a) is the way to beat, so there is no need for the C
 * twin here; on the PC it keeps the code path in use. */
typedef struct cand_msqr { bc_target t; void (*f)(uint32_t *, const uint32_t *, const uint32_t *, uint32_t, size_t); } cand_msqr;
static const cand_msqr msqrs[] = {
#ifdef BC_AMIGA
    { BC_T_020, bc_mont_sqr_020 },           /* mulu.l 64: never on a 68060 */
    { BC_T_060, bc_mont_sqr_060 }
#else
    { BC_T_C, bc_mont_sqr_c }
#endif
};
/* The curve field. The C twin with 64-bit products is a mulu.l too. */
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
static const bc_fe_kernels *const fes[] = { &bc_fe_kernels_n, &bc_fe_kernels_c, &fe_060, &fe_020 };
#else
static const bc_fe_kernels *const fes[] = { &bc_fe_kernels_n, &bc_fe_kernels_c };
#endif

/* microseconds for one 3072-bit Montgomery product (or square, with sq),
 * best of three; a candidate that cannot win any more is not timed again (a
 * C product takes a good part of a second on a slow 68020) */
static uint64_t time_mont(void (*f)(uint32_t *, const uint32_t *, const uint32_t *, const uint32_t *, uint32_t, size_t),
                          void (*sq)(uint32_t *, const uint32_t *, const uint32_t *, uint32_t, size_t),
                          uint64_t limit)
{
    static uint32_t out[BC_SRP_NW];
    uint64_t t0, best = ~(uint64_t)0;
    int i;
    if (!clk) return best;
    for (i = 0; i < 3; i++) {
        t0 = clk(clk_ctx);
        if (sq) sq(out, bc_srp_R2, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW);
        else f(out, bc_srp_R2, bc_srp_RmodN, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW);
        t0 = clk(clk_ctx) - t0;
        if (t0 < best) best = t0;
        if (best / 2 > limit) break;
    }
    return best;
}

/* R2 * 1 / R = R mod N and R2 * (R mod N) / R = R2, the second also into an
 * operand: a wrong kernel shows its colours */
static int mont_ok(void (*f)(uint32_t *, const uint32_t *, const uint32_t *, const uint32_t *, uint32_t, size_t))
{
    static uint32_t one[BC_SRP_NW], out[BC_SRP_NW];
    one[0] = 1;
    f(out, bc_srp_R2, one, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW);
    if (memcmp(out, bc_srp_RmodN, sizeof out)) return 0;
    f(out, bc_srp_R2, out, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW);
    return memcmp(out, bc_srp_R2, sizeof out) == 0;
}

/* (R mod N)^2 / R = R mod N, and R2^2 / R as the product kernel has it, in
 * place */
static int msqr_ok(void (*f)(uint32_t *, const uint32_t *, const uint32_t *, uint32_t, size_t),
                   void (*mul)(uint32_t *, const uint32_t *, const uint32_t *, const uint32_t *, uint32_t, size_t))
{
    static uint32_t out[BC_SRP_NW], want[BC_SRP_NW];
    f(out, bc_srp_RmodN, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW);
    if (memcmp(out, bc_srp_RmodN, sizeof out)) return 0;
    mul(want, bc_srp_R2, bc_srp_R2, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW);
    memcpy(out, bc_srp_R2, sizeof out);
    f(out, out, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW);
    return memcmp(out, want, sizeof out) == 0;
}

/* microseconds for 4 multiplies and 4 squarings, best of three */
static uint64_t time_fe(const bc_fe_kernels *k)
{
    bc_fe h = { 1, 2, 3, 4, 5, 6, 7, 8 };
    uint64_t t0, best = ~(uint64_t)0;
    int i, n;
    if (!clk) return best;
    for (n = 0; n < 3; n++) {
        t0 = clk(clk_ctx);
        for (i = 0; i < 4; i++) {
            k->mul(h, h, h);
            k->sq(h, h);
        }
        t0 = clk(clk_ctx) - t0;
        if (t0 < best) best = t0;
    }
    return best;
}

/* the RFC 8439 2.3.2 block-function vector (key 00..1f, counter 1);
 * the first 16 bytes must match */
static int chacha_ok(void (*f)(uint8_t *, const uint32_t *, const uint8_t *, uint32_t, size_t))
{
    static const uint8_t nonce[12] = { 0, 0, 0, 9, 0, 0, 0, 0x4a, 0, 0, 0, 0 };
    uint32_t key[8];
    uint8_t out[64];
    int i;
    for (i = 0; i < 8; i++)
        key[i] = (uint32_t)(4 * i) | ((uint32_t)(4 * i + 1) << 8) |
                 ((uint32_t)(4 * i + 2) << 16) | ((uint32_t)(4 * i + 3) << 24);
    f(out, key, nonce, 1, 1);
    return memcmp(out, st_cc_out, sizeof st_cc_out) == 0;   /* the whole block */
}

/* a full Poly1305 run over bytes 0..63 with the self-test key; the tag
 * must match */
static int poly_ok(void (*f)(uint32_t *, const uint32_t *, const uint8_t *, size_t, uint32_t))
{
    bc_kernels k;
    bc_poly1305 p;
    uint8_t msg[64], tag[16];
    int i;
    for (i = 0; i < 64; i++)
        msg[i] = (uint8_t)i;
    k.poly1305_blocks = f;
    bc_poly1305_init(&p, &k, st_pm_key);
    bc_poly1305_update(&p, msg, 64);
    bc_poly1305_final(&p, tag);
    return memcmp(tag, st_pm_tag, 16) == 0;
}

/* microseconds for 64 blocks, best of three; ~0 without a clock */
static uint64_t time_poly(void (*f)(uint32_t *, const uint32_t *, const uint8_t *, size_t, uint32_t))
{
    static uint8_t m[16 * 64];
    uint32_t h[5] = { 0 }, r[5] = { 1, 2, 3, 4, 5 };
    uint64_t t0, best = ~(uint64_t)0;
    int i;
    if (!clk) return best;
    for (i = 0; i < 3; i++) {
        t0 = clk(clk_ctx);
        f(h, r, m, 64, 1UL << 24);
        t0 = clk(clk_ctx) - t0;
        if (t0 < best) best = t0;
    }
    return best;
}

/* The audition itself, one block per kernel: skip what does not match a
 * forced target (the C reference always stays in as a fallback), skip
 * what traps on this CPU, verify, time, keep the best. A forced target
 * gets time 0, so it wins as soon as it passes its vector. */
int bc_kernels_select(bc_kernels *k, bc_target force)
{
    size_t i;
    memset(k, 0, sizeof *k);

    /* Back when there was one candidate per kernel there was nothing to
     * time; the timing loop arrived with the first assembler variant (#8). */
    {
        uint64_t best = ~(uint64_t)0;
        for (i = 0; i < sizeof chachas / sizeof chachas[0]; i++) {
            uint64_t t;
            if (force != BC_T_COUNT && force != chachas[i].t && chachas[i].t != BC_T_C) continue;
            if (!chacha_ok(chachas[i].f)) continue;
            t = time_chacha(chachas[i].f);
            if (force == chachas[i].t) t = 0;            /* forced: take it */
            if (!k->chacha20_blocks || t < best) {
                best = t;
                k->chacha20_blocks = chachas[i].f;
                k->chosen[0] = chachas[i].t;
            }
        }
    }
    {
        bc_target cpu = bc_cpu_detect();
        uint64_t best = ~(uint64_t)0;
        for (i = 0; i < sizeof polys / sizeof polys[0]; i++) {
            uint64_t t;
            if (force != BC_T_COUNT && force != polys[i].t && polys[i].t != BC_T_C) continue;
            /* the 64-bit mulu.l traps on the 68060 (and its variants): keep out */
            if (polys[i].t == BC_T_020 && (cpu == BC_T_060 || cpu == BC_T_060NOFPU)) continue;
            if (!poly_ok(polys[i].f)) continue;
            t = time_poly(polys[i].f);
            if (force == polys[i].t) t = 0;
            if (!k->poly1305_blocks || t < best) {
                best = t;
                k->poly1305_blocks = polys[i].f;
                k->chosen[1] = polys[i].t;
            }
        }
    }
    {
        bc_target cpu = bc_cpu_detect();
        uint64_t best = ~(uint64_t)0;
        /* from the end: a C product takes a third of a second on a slow
         * 68020, and once a fast kernel has set the mark it runs once only.
         * <= because without a clock the C reference (index 0) shall win. */
        for (i = sizeof monts / sizeof monts[0]; i-- > 0; ) {
            uint64_t t;
            if (force != BC_T_COUNT && force != monts[i].t && (monts[i].t != BC_T_C || k->mont_mul)) continue;
            if (monts[i].t == BC_T_020 && (cpu == BC_T_060 || cpu == BC_T_060NOFPU)) continue;
            if (!mont_ok(monts[i].f)) continue;
            t = time_mont(monts[i].f, NULL, best);
            if (!k->mont_mul || t <= best) {
                best = t;
                k->mont_mul = monts[i].f;
                k->chosen[2] = monts[i].t;
            }
        }
    }
    if (k->mont_mul) {       /* squares: only what beats the chosen product */
        bc_target cpu = bc_cpu_detect();
        uint64_t best = time_mont(k->mont_mul, NULL, ~(uint64_t)0);
        k->chosen[5] = k->chosen[2];
        for (i = 0; i < sizeof msqrs / sizeof msqrs[0]; i++) {
            uint64_t t;
            if (force != BC_T_COUNT && force != msqrs[i].t) continue;
            if (msqrs[i].t == BC_T_020 && (cpu == BC_T_060 || cpu == BC_T_060NOFPU)) continue;
            if (!msqr_ok(msqrs[i].f, k->mont_mul)) continue;
            t = time_mont(NULL, msqrs[i].f, best);
            if (force == msqrs[i].t) t = 0;
            if (t < best) {
                best = t;
                k->mont_sqr = msqrs[i].f;
                k->chosen[5] = msqrs[i].t;
            }
        }
    }
    {   /* the curve field; the narrow C set is the fallback everywhere */
        bc_target cpu = bc_cpu_detect();
        uint64_t best = ~(uint64_t)0;
        const bc_fe_kernels *pick = NULL;
        for (i = 0; i < sizeof fes / sizeof fes[0]; i++) {
            uint64_t t;
            if (force != BC_T_COUNT && force != fes[i]->t && fes[i] != &bc_fe_kernels_n) continue;
            /* 64-bit products, C or assembler: never on a 68060 */
            if ((fes[i]->t == BC_T_020 || fes[i]->t == BC_T_C) &&
                (cpu == BC_T_060 || cpu == BC_T_060NOFPU)) continue;
            if (bc_fe_selftest(fes[i])) continue;
            t = time_fe(fes[i]);
            if (force == fes[i]->t) t = 0;
            if (!pick || t < best) {
                best = t;
                pick = fes[i];
            }
        }
        if (!pick)
            return -1;
        bc_fe_k = *pick;
        k->chosen[4] = pick->t;
    }
    k->alac_pack = bc_alac_pack_fast;
    k->chosen[3] = BC_T_C;
    return (k->chacha20_blocks && k->poly1305_blocks && k->mont_mul) ? 0 : -1;
}

static const char *kernels_missing(const bc_kernels *k)
{
    if (!k->chacha20_blocks) return "ChaCha20";
    if (!k->poly1305_blocks) return "Poly1305";
    if (!k->mont_mul) return "Montgomery product";
    return "curve field";
}

/* A field set passes its own vectors and then gets a whole curve wrong:
 * possible with an assembler built by another vasm, or a compiler that
 * gets one of the C sets wrong. Each set gets its turn, the narrow C set
 * (the one that never needs a 64-bit product) last; only when every set
 * fails does the start fail. Belt and braces. */
int bc_curve_recheck(bc_kernels *k)
{
    bc_target cpu = bc_cpu_detect();
    int rc = bc_hash_selftest();
    size_t i;
    for (i = sizeof fes / sizeof fes[0]; (rc == -2 || rc == -3) && i-- > 0; ) {
        if ((fes[i]->t == BC_T_020 || fes[i]->t == BC_T_C) &&
            (cpu == BC_T_060 || cpu == BC_T_060NOFPU)) continue;
        if (!memcmp(fes[i], &bc_fe_k, sizeof bc_fe_k)) continue;   /* the one that failed */
        if (bc_fe_selftest(fes[i])) continue;
        bc_fe_k = *fes[i];
        k->chosen[4] = fes[i]->t;
        rc = bc_hash_selftest();
    }
    return rc;
}

int bc_crypto_start(bc_kernels *k, bc_target force, const char **what)
{
    int rc;
    *what = 0;
    if (bc_kernels_select(k, force)) {
        *what = kernels_missing(k);
        return -1;
    }
    rc = bc_curve_recheck(k);
    if (rc) {
        *what = rc == -1 ? "SHA-512" : rc == -2 ? "X25519" : "Ed25519";
        return -1;
    }
    return 0;
}

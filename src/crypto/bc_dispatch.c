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
#endif
static const cand_mont monts[] = {
    { BC_T_C, bc_mont_mul_c },
    { BC_T_060, bc_mont_mul_n },              /* 32-bit products only */
#ifdef BC_AMIGA
    { BC_T_020, bc_mont_mul_020 },           /* mulu.l 64: never on a 68060 */
#endif
};

/* microseconds for one 3072-bit Montgomery product, best of three */
static uint64_t time_mont(void (*f)(uint32_t *, const uint32_t *, const uint32_t *, const uint32_t *, uint32_t, size_t))
{
    static uint32_t out[BC_SRP_NW];
    uint64_t t0, best = ~(uint64_t)0;
    int i;
    if (!clk) return best;
    for (i = 0; i < 3; i++) {
        t0 = clk(clk_ctx);
        f(out, bc_srp_R2, bc_srp_RmodN, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW);
        t0 = clk(clk_ctx) - t0;
        if (t0 < best) best = t0;
    }
    return best;
}

/* R2 * 1 / R = R mod N: one product, and a wrong kernel shows its colours */
static int mont_ok(void (*f)(uint32_t *, const uint32_t *, const uint32_t *, const uint32_t *, uint32_t, size_t))
{
    static uint32_t one[BC_SRP_NW], out[BC_SRP_NW];
    one[0] = 1;
    f(out, bc_srp_R2, one, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW);
    return memcmp(out, bc_srp_RmodN, sizeof out) == 0;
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
        for (i = 0; i < sizeof monts / sizeof monts[0]; i++) {
            uint64_t t;
            if (force != BC_T_COUNT && force != monts[i].t && monts[i].t != BC_T_C) continue;
            if (monts[i].t == BC_T_020 && (cpu == BC_T_060 || cpu == BC_T_060NOFPU)) continue;
            if (!mont_ok(monts[i].f)) continue;
            t = time_mont(monts[i].f);
            if (force == monts[i].t) t = 0;
            if (!k->mont_mul || t < best) {
                best = t;
                k->mont_mul = monts[i].f;
                k->chosen[2] = monts[i].t;
            }
        }
    }
    k->alac_pack = bc_alac_pack_fast;
    k->chosen[3] = BC_T_C;
    return (k->chacha20_blocks && k->poly1305_blocks && k->mont_mul) ? 0 : -1;
}

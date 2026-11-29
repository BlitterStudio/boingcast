/* bc_bench.c - BoingCastBench: the cycle counter's confession booth. How
 * fast this machine runs the work the stream and the pairing need, and what
 * share of the CPU the realtime stream would take. Uses the host only for
 * the clock; the self-tests must pass before anything is timed, because a
 * fast wrong answer is still a wrong answer.
 *
 *   BoingCastBench [QUICK]
 */
#include <stdio.h>
#include <string.h>
#include "../src/host/bc_host.h"
#include "../src/crypto/bc_aead.h"
#include "../src/crypto/bc_hash.h"
#include "../src/crypto/bc_srp.h"
#include "../src/crypto/bc_crypto_ref.h"
#include "../src/crypto/bc_fe25519.h"
#include "../src/crypto/bc_srp_group.h"
#include "../src/audio/bc_alac.h"

#define PKT 1408
#define STREAM_BPS 176400UL          /* bytes of PCM per second */
#define PACKETS_PER_S 125UL

static const bc_env *env;
static uint8_t buf[PKT + 64], tag[16], key[32];
static int16_t frames[352 * 2];

static uint64_t now(void) { return env->now_us(env->ctx); }

/* Hammer f until at least min_us have passed; returns calls per second *
 * 1000 (milli-calls, so slow machines still get a non-zero score). */
static unsigned long rate(void (*f)(void), uint64_t min_us, unsigned long *calls_out)
{
    uint64_t t0 = now(), t;
    unsigned long n = 0;
    do { f(); n++; t = now(); } while (t - t0 < min_us);
    *calls_out = n;
    return (unsigned long)((uint64_t)n * 1000000000UL / (t - t0));   /* milli-calls/s */
}

/* The contestants: one packet's worth of each per call. */
static const bc_kernels *K;
static void f_chacha(void) { uint32_t kw[8] = { 1 }; static uint8_t nn[12]; K->chacha20_blocks(buf, kw, nn, 1, PKT / 64); }
static void f_poly(void)
{
    bc_poly1305 p;
    bc_poly1305_init(&p, K, key);
    bc_poly1305_update(&p, buf, PKT);
    bc_poly1305_final(&p, tag);
}
static void f_aead(void)
{
    bc_aead_packet p;
    p.data = buf; p.len = PKT; p.aad = buf; p.aad_len = 8; p.tag = tag;
    memset(p.nonce, 0, 12);
    bc_aead_seal_batch(K, key, &p, 1);
}
static void f_alac(void) { K->alac_pack(buf, frames); }
static uint32_t num[BC_SRP_NW], fe1[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
static void f_mmul(void) { K->mont_mul(num, bc_srp_R2, bc_srp_RmodN, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW); }
static void f_msqr(void)
{
    if (K->mont_sqr) K->mont_sqr(num, bc_srp_R2, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW);
    else K->mont_mul(num, bc_srp_R2, bc_srp_R2, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW);
}
/* ten each, the clock costs more than one */
static void f_femul(void) { int i; for (i = 0; i < 10; i++) bc_fe_k.mul(fe1, fe1, fe1); }
static void f_fesq(void) { int i; for (i = 0; i < 10; i++) bc_fe_k.sq(fe1, fe1); }
static void f_sha(void) { uint8_t o[64]; bc_sha512(buf, PKT, o); }

/* One result line in KB/s; for per-packet work also the CPU share that
 * 125 packets a second would eat. */
static void line(bc_host *h, const char *name, unsigned long mps, unsigned long bytes_per_call)
{
    char m[160];
    unsigned long kbs = (unsigned long)((uint64_t)mps * bytes_per_call / 1024 / 1000);
    sprintf(m, "  %-22s %8lu KB/s", name, kbs);
    if (bytes_per_call == PKT || bytes_per_call == 352 * 4) {
        /* share of one second spent on the stream's 125 packets */
        unsigned long pct10 = mps ? (unsigned long)((uint64_t)PACKETS_PER_S * 1000 * 1000 / mps) : 0;
        sprintf(m + strlen(m), "   stream needs %lu.%lu %% CPU", pct10 / 10, pct10 % 10);
    }
    strcat(m, "\n");
    bc_host_print(h, m);
}

/* One kernel call in microseconds, from milli-calls per second. */
static void each(bc_host *h, const char *name, unsigned long mps, unsigned long per_call)
{
    char m[100];
    sprintf(m, "  %-22s %8lu us\n", name, mps ? (unsigned long)((uint64_t)1000000000UL / per_call / mps) : 0UL);
    bc_host_print(h, m);
}

/* One-shot timing line in ms since t0. */
static void timed(bc_host *h, const char *name, uint64_t t0)
{
    char m[100];
    uint64_t us = now() - t0;
    sprintf(m, "  %-22s %8lu ms\n", name, (unsigned long)(us / 1000));
    bc_host_print(h, m);
}

/* The whole show: CPU class and chosen kernels, the per-packet stream work
 * (0.3 s per test with QUICK, else 2 s), then the once-per-connection
 * pairing math, each timed once. */
int bc_bench_run(bc_host *h, int quick);
int bc_bench_run(bc_host *h, int quick)
{
    static const char *tn[] = { "C", "68020/030", "68040", "68060", "68060 no FPU", "Emu68", "68080" };
    uint64_t min_us = quick ? 300000UL : 2000000UL, t0;
    unsigned long n, r;
    char m[200];
    int i;

    env = bc_host_env(h);
    K = bc_host_kernels(h);
    for (i = 0; i < PKT + 64; i++) buf[i] = (uint8_t)i;
    for (i = 0; i < 704; i++) frames[i] = (int16_t)(i * 37);
    for (i = 0; i < 32; i++) key[i] = (uint8_t)(i * 3);

    sprintf(m, "BoingCastBench: CPU class %s, kernels chacha=%s poly=%s mont=%s sqr=%s curves=%s\n",
            tn[bc_cpu_detect()], tn[K->chosen[0]], tn[K->chosen[1]], tn[K->chosen[2]],
            K->mont_sqr ? tn[K->chosen[5]] : "mont", tn[K->chosen[4]]);
    bc_host_print(h, m);
    bc_host_print(h, "per 1408-byte packet (the stream sends 125 a second):\n");
    r = rate(f_chacha, min_us, &n); line(h, "ChaCha20", r, PKT);
    r = rate(f_poly, min_us, &n);   line(h, "Poly1305", r, PKT);
    r = rate(f_aead, min_us, &n);   line(h, "AEAD (both + setup)", r, PKT);
    r = rate(f_alac, min_us, &n);   line(h, "ALAC pack (352 frames)", r, 352 * 4);
    r = rate(f_sha, min_us, &n);    line(h, "SHA-512", r, PKT);

    bc_host_print(h, "pairing (once per connection):\n");
    r = rate(f_femul, min_us, &n);  each(h, "curve field multiply", r, 10);
    r = rate(f_fesq, min_us, &n);   each(h, "curve field square", r, 10);
    r = rate(f_mmul, min_us, &n);   each(h, "SRP product", r, 1);
    r = rate(f_msqr, min_us, &n);   each(h, "SRP square", r, 1);
    {
        uint8_t priv[32], pub[32], peer[32], sh[32], sig[64];
        memset(priv, 7, 32);
        memset(peer, 9, 32);
        t0 = now();
        bc_x25519_public(pub, priv);
        bc_x25519_shared(sh, priv, pub);
        timed(h, "X25519 (2 multiplies)", t0);
        t0 = now();
        bc_ed25519_sign(sig, key, buf, 100);
        timed(h, "Ed25519 sign", t0);
        bc_ed25519_public(pub, key);
        t0 = now();
        bc_ed25519_verify(sig, pub, buf, 100);
        timed(h, "Ed25519 verify", t0);
        (void)peer;
    }
    {
        bc_srp *s = (bc_srp *)env->alloc(env->ctx, sizeof(bc_srp));
        if (s) {
            memset(s, 0, sizeof *s);
            t0 = now();
            bc_srp_start(s, K, key);
            timed(h, "SRP g^a (ahead, idle)", t0);
            t0 = now();
            bc_srp_process(s, "3939", buf, 16, buf + 100, 384);
            timed(h, "SRP M3 (g^x, S)", t0);
            bc_srp_clear(s);
            env->free(env->ctx, s);
        }
    }
    return 0;
}

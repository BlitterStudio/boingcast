/* bc_zzcrypto.c - a ZZ9000's crypto service as a coprocessor. See
 * bc_zzcrypto.h. The reference for every exam is the 68k's own code, which
 * passed its known answers at start (bc_crypto_start). */
#include <stdio.h>
#include <string.h>
#include "bc_zzcrypto.h"
#include "bc_aead.h"
#include "bc_bignum.h"
#include "bc_crypto_ref.h"
#include "bc_srp_group.h"

static const uint8_t base9[32] = { 9 };

/* ---- the hooks ---- */

/* Busy or a refused input (a low-order peer: the card will not hand out an
 * all-zero secret) go to the 68k for this call; anything else means the
 * card is not to be trusted with the next one either. */
static int answer(bc_zz *z, int st, bc_bool *on)
{
    if (st == BC_ZZS_OK)
        return 0;
    if (st == BC_ZZS_BUSY || st == BC_ZZS_BAD_REQUEST || st == BC_ZZS_DECLINE) {
        z->busy++;
        return -1;
    }
    z->faults++;
    *on = BC_FALSE;
    return -1;
}

static int hook_x25519(void *ctx, uint8_t out[32], const uint8_t scalar[32], const uint8_t *point)
{
    bc_zz *z = (bc_zz *)ctx;
    if (!z->kx_on || (!point && !z->base_on))
        return -1;
    return answer(z, z->ops.x25519(z->ops.ctx, out, scalar, point ? point : base9), &z->kx_on);
}

static int hook_powmod(void *ctx, uint8_t *out, const uint8_t *base, const uint8_t *e, size_t e_len,
                       const uint8_t *m, size_t m_len)
{
    bc_zz *z = (bc_zz *)ctx;
    if (!z->pow_on)
        return -1;
    return answer(z, z->ops.modpow(z->ops.ctx, out, base, e, e_len, m, m_len), &z->pow_on);
}

static int hook_seal(void *ctx, const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad,
                     size_t aad_len, uint8_t *data, size_t len, uint8_t tag[16])
{
    bc_zz *z = (bc_zz *)ctx;
    int st;
    if (!z->aead_on)
        return -1;
    st = z->ops.seal(z->ops.ctx, key, nonce, aad, aad_len, data, len, tag);
    if (st == BC_ZZS_OK)
        return 0;
    if (st == BC_ZZS_DECLINE)               /* not for the card (size, task) */
        return -1;
    /* the stream cannot wait for a busy card 125 times a second: from the
     * first refusal on the 68k seals everything (this packet too, the
     * card left it untouched) */
    z->faults++;
    z->aead_on = BC_FALSE;
    return -1;
}

/* ---- the exams ---- */

static void fill(uint8_t *p, size_t n, unsigned seed)
{
    size_t i;
    for (i = 0; i < n; i++)
        p[i] = (uint8_t)(seed + i * 37 + (i >> 3));
}

static uint64_t clock_of(uint64_t (*now_us)(void *), void *c) { return now_us ? now_us(c) : 0; }

/* X25519 with a peer that is not the base point, then the base point
 * itself (a public key); 0 for a shared secret that matches, base_ok says
 * whether the public key matched too. */
static int exam_x25519(bc_zz *z, bc_bool *base_ok)
{
    uint8_t s1[32], s2[32], peer[32], want[32], got[32];
    int ok;
    fill(s1, 32, 3);
    fill(s2, 32, 101);
    s1[0] &= 248; s1[31] &= 127; s1[31] |= 64;
    bc_x25519_public(peer, s2);
    if (bc_x25519_shared(want, s1, peer))
        return -1;
    ok = z->ops.x25519(z->ops.ctx, got, s1, peer) == BC_ZZS_OK && !memcmp(got, want, 32);
    bc_x25519_public(want, s1);
    *base_ok = ok && z->ops.x25519(z->ops.ctx, got, s1, base9) == BC_ZZS_OK && !memcmp(got, want, 32);
    bc_wipe(s1, sizeof s1);
    bc_wipe(s2, sizeof s2);
    return ok ? 0 : -1;
}

/* One exponentiation in the SRP group, against the 68k's window loop */
static int exam_modpow(bc_zz *z, const bc_kernels *k)
{
    static uint32_t table[16 * BC_SRP_NW];
    static uint8_t b[384], n[384], got[384], want[384];
    uint32_t w[BC_SRP_NW], one[BC_SRP_NW], acc[BC_SRP_NW];
    uint8_t e[24];
    static const uint32_t plain_one[BC_SRP_NW] = { 1 };
    bc_kernels kk = *k;
    int st;
    kk.modexp_hw = NULL;
    kk.powmod_hw = NULL;
    fill(b, 384, 7);
    b[0] &= 0x7F;                           /* below N (whose top byte is 0xFF) */
    fill(e, sizeof e, 55);
    bc_bn_to_be(n, bc_srp_N, BC_SRP_NW);
    bc_bn_from_be(w, BC_SRP_NW, b, 384);
    kk.mont_mul(w, w, bc_srp_R2, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW);          /* to Montgomery */
    kk.mont_mul(one, plain_one, bc_srp_R2, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW);
    bc_bn_modexp_mont(&kk, acc, w, e, sizeof e, bc_srp_N, BC_SRP_M0INV, one, BC_SRP_NW, table, NULL, NULL);
    kk.mont_mul(acc, acc, plain_one, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW);     /* back */
    bc_bn_to_be(want, acc, BC_SRP_NW);
    st = z->ops.modpow(z->ops.ctx, got, b, e, sizeof e, n, 384);
    if (st == BC_ZZS_BUSY)
        st = z->ops.modpow(z->ops.ctx, got, b, e, sizeof e, n, 384);         /* one more try */
    return st == BC_ZZS_OK && !memcmp(got, want, 384) ? 0 : -1;
}

/* Eight audio-sized seals each way: the same bytes, and the times. */
static int exam_aead(bc_zz *z, const bc_kernels *k, uint64_t (*now_us)(void *), void *c,
                     uint64_t *t68, uint64_t *tzz)
{
    enum { LEN = 1408, ROUNDS = 8 };
    static uint8_t buf[2][LEN + 16];
    uint8_t key[32], aad[8];
    bc_kernels kk = *k;
    bc_aead_packet p;
    uint64_t t0;
    int r, i, ok = 1;
    kk.aead_hw = NULL;
    fill(key, 32, 9);
    fill(aad, 8, 0x80);
    for (r = 0; r < 2; r++) {
        uint8_t *d = buf[r];
        fill(d, LEN, 11);
        t0 = clock_of(now_us, c);
        for (i = 0; i < ROUNDS; i++) {
            memset(&p, 0, sizeof p);
            p.data = d; p.len = LEN; p.aad = aad; p.aad_len = sizeof aad; p.tag = d + LEN;
            bc_nonce_counter(p.nonce, 0, (uint32_t)i);
            if (r == 0)
                bc_aead_seal_batch(&kk, key, &p, 1);
            else if (z->ops.seal(z->ops.ctx, key, p.nonce, aad, sizeof aad, d, LEN, d + LEN) != BC_ZZS_OK)
                ok = 0;
        }
        t0 = clock_of(now_us, c) - t0;
        if (r) *tzz = t0; else *t68 = t0;
    }
    bc_wipe(key, sizeof key);
    return ok && !memcmp(buf[0], buf[1], LEN + 16) ? 0 : -1;
}

int bc_zz_attach(bc_zz *z, bc_kernels *k, const bc_zz_ops *ops,
                 uint64_t (*now_us)(void *), void *clk_ctx)
{
    uint64_t t0, kx_us = 0, pow_us = 0, a68 = 0, azz = 0;
    bc_bool base_ok = BC_FALSE;
    int n;
    memset(z, 0, sizeof *z);
    z->ops = *ops;
    z->curve.ctx = z->pow.ctx = z->aead.ctx = z;
    z->curve.x25519 = hook_x25519;          /* Ed25519: NULL, the 68k does it */
    z->pow.name = "ZZ9000";
    z->pow.powmod = hook_powmod;
    z->aead.seal = hook_seal;
    n = sprintf(z->note, "ZZ9000:");

    if (ops->x25519 && !bc_hash_curve_hw()) {
        t0 = clock_of(now_us, clk_ctx);
        if (exam_x25519(z, &base_ok) == 0) {
            kx_us = clock_of(now_us, clk_ctx) - t0;
            z->kx_on = BC_TRUE;
            z->base_on = base_ok;
            bc_hash_set_curve_hw(&z->curve);
            z->curve_set = BC_TRUE;
            z->use |= BC_ZZ_USE_X25519;
            n += sprintf(z->note + n, " X25519 %lu us%s;", (unsigned long)kx_us,
                         base_ok ? "" : " (public keys on the 68k)");
        } else {
            n += sprintf(z->note + n, " X25519 wrong, not used;");
        }
    }
    if (ops->modpow && !k->modexp_hw && !k->powmod_hw) {
        t0 = clock_of(now_us, clk_ctx);
        if (exam_modpow(z, k) == 0) {
            pow_us = clock_of(now_us, clk_ctx) - t0;
            z->pow_on = BC_TRUE;
            k->powmod_hw = &z->pow;
            z->use |= BC_ZZ_USE_POWMOD;
            n += sprintf(z->note + n, " SRP test %lu us;", (unsigned long)pow_us);
        } else {
            n += sprintf(z->note + n, " SRP wrong or busy, not used;");
        }
    }
    if (ops->seal && !k->aead_hw) {
        if (exam_aead(z, k, now_us, clk_ctx, &a68, &azz) != 0) {
            n += sprintf(z->note + n, " ChaCha20-Poly1305 wrong, not used;");
        } else {
            n += sprintf(z->note + n, " 8 packets 68k %lu us, card %lu us;",
                         (unsigned long)a68, (unsigned long)azz);
            if (now_us && azz < a68) {      /* only when the trip pays off */
                z->aead_on = BC_TRUE;
                k->aead_hw = &z->aead;
                z->use |= BC_ZZ_USE_AEAD;
            }
        }
    }
    if (n > 0 && z->note[n - 1] == ';')
        z->note[n - 1] = 0;
    return z->use;
}

void bc_zz_detach(bc_zz *z, bc_kernels *k)
{
    if (k && k->powmod_hw == &z->pow)
        k->powmod_hw = NULL;
    if (k && k->aead_hw == &z->aead)
        k->aead_hw = NULL;
    if (z->curve_set && bc_hash_curve_hw() == &z->curve)
        bc_hash_set_curve_hw(NULL);
    z->curve_set = BC_FALSE;
    z->kx_on = z->pow_on = z->aead_on = BC_FALSE;
    z->use = 0;
}

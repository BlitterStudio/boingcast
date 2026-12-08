/* bc_zzcrypto.c - a ZZ9000's crypto service as a coprocessor. See
 * bc_zzcrypto.h. The exams for the pairing are fixed known answers
 * (bc_zz_kat.h): a card's start must not cost the 68k an exponentiation.
 * Only the stream's exam runs the 68k, because it is a race as well. */
#include <stdio.h>
#include <string.h>
#include "bc_zzcrypto.h"
#include "bc_zz_kat.h"
#include "bc_aead.h"
#include "bc_bignum.h"
#include "bc_crypto_ref.h"
#include "bc_srp_group.h"

#define WRONG (-2)                  /* an exam's verdict, next to the card's status codes */
#define BUSY_TRIES 5

static const uint8_t base9[32] = { 9 };

static void pause_of(const bc_zz *z)
{
    if (z->ops.pause) z->ops.pause(z->ops.ctx);
}

/* ---- the card's operations, as the hooks and the exams call them ---- */

/* the scalar clamped as RFC 7748 wants it, whatever the caller and the
 * card make of that duty */
static int kx(bc_zz *z, uint8_t out[32], const uint8_t scalar[32], const uint8_t point[32])
{
    uint8_t s[32];
    int st;
    memcpy(s, scalar, 32);
    s[0] &= 248; s[31] &= 127; s[31] |= 64;
    st = z->ops.x25519(z->ops.ctx, out, s, point);
    bc_wipe(s, sizeof s);
    return st;
}

/* an exponentiation is worth waiting for: a busy card gets a few more
 * tries before the 68k spends its seconds */
static int modpow(bc_zz *z, uint8_t *out, const uint8_t *base, const uint8_t *e, size_t e_len,
                  const uint8_t *m, size_t m_len)
{
    int st = BC_ZZS_BUSY, i;
    for (i = 0; i < BUSY_TRIES && st == BC_ZZS_BUSY; i++) {
        if (i) pause_of(z);
        st = z->ops.modpow(z->ops.ctx, out, base, e, e_len, m, m_len);
    }
    return st;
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
 * itself (a public key). The card's status, or WRONG; base_ok says whether
 * the public key matched too, base_st what the card said to that. */
static int exam_x25519(bc_zz *z, bc_bool *base_ok, int *base_st)
{
    uint8_t got[32];
    int st = kx(z, got, bc_zz_kat_priv, bc_zz_kat_peer);
    *base_ok = BC_FALSE;
    *base_st = BC_ZZS_OK;
    if (st != BC_ZZS_OK)
        return st;
    if (memcmp(got, bc_zz_kat_shared, 32))
        return WRONG;
    *base_st = kx(z, got, bc_zz_kat_priv, base9);
    *base_ok = *base_st == BC_ZZS_OK && !memcmp(got, bc_zz_kat_pub, 32);
    return BC_ZZS_OK;
}

/* One exponentiation in the SRP group. */
static int exam_modpow(bc_zz *z)
{
    static uint8_t b[384], n[384], got[384];
    uint8_t e[BC_ZZ_KAT_EXP];               /* an odd length, as SRP's exponents have */
    int st;
    fill(b, 384, 7);
    b[0] &= 0x7F;                           /* below N (whose top byte is 0xFF) */
    fill(e, sizeof e, 55);
    bc_bn_to_be(n, bc_srp_N, BC_SRP_NW);
    st = modpow(z, got, b, e, sizeof e, n, 384);
    if (st == BC_ZZS_OK && memcmp(got, bc_zz_kat_pow, 384))
        st = WRONG;
    return st;
}

/* Eight audio-sized seals each way: the same bytes, and the times. The
 * lengths differ by a byte each, as the stream's packets do (every
 * remainder of four takes another path over the bus). The first refusal
 * ends it. */
static int exam_aead(bc_zz *z, const bc_kernels *k, uint64_t (*now_us)(void *), void *c,
                     uint64_t *t68, uint64_t *tzz)
{
    enum { LEN = 1408, ROUNDS = 8 };
    static uint8_t buf[2][LEN + 16];
    uint8_t key[32], aad[8], sum[2][16];
    bc_kernels kk = *k;
    bc_aead_packet p;
    uint64_t t0;
    int r, i, st = BC_ZZS_OK;
    kk.aead_hw = NULL;
    fill(key, 32, 9);
    fill(aad, 8, 0x80);
    for (r = 1; r >= 0 && st == BC_ZZS_OK; r--) {      /* the card first: no 68k time for a dead one */
        uint8_t *d = buf[r];
        fill(d, LEN, 11);
        memset(sum[r], 0, sizeof sum[r]);
        t0 = clock_of(now_us, c);
        for (i = 0; i < ROUNDS && st == BC_ZZS_OK; i++) {
            size_t len = LEN - (size_t)i, j;
            memset(&p, 0, sizeof p);
            p.data = d; p.len = len; p.aad = aad; p.aad_len = sizeof aad; p.tag = d + len;
            bc_nonce_counter(p.nonce, 0, (uint32_t)i);
            if (r == 0)
                bc_aead_seal_batch(&kk, key, &p, 1);
            else
                st = z->ops.seal(z->ops.ctx, key, p.nonce, aad, sizeof aad, d, len, d + len);
            for (j = 0; j < 16; j++) sum[r][j] ^= d[len + j];   /* every round's tag counts */
        }
        t0 = clock_of(now_us, c) - t0;
        if (r) *tzz = t0; else *t68 = t0;
    }
    bc_wipe(key, sizeof key);
    if (st == BC_ZZS_OK && (memcmp(buf[0], buf[1], LEN + 16) || memcmp(sum[0], sum[1], 16)))
        st = WRONG;
    return st;
}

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
    return answer(z, kx(z, out, scalar, point ? point : base9), &z->kx_on);
}

static int hook_powmod(void *ctx, uint8_t *out, const uint8_t *base, const uint8_t *e, size_t e_len,
                       const uint8_t *m, size_t m_len)
{
    bc_zz *z = (bc_zz *)ctx;
    if (z->pow_later) {                     /* the card was busy at start: the exam now */
        int st = exam_modpow(z);
        if (st == BC_ZZS_BUSY) {
            z->busy++;
            return -1;
        }
        z->pow_later = BC_FALSE;
        z->pow_on = st == BC_ZZS_OK;
        if (!z->pow_on) z->faults++;
    }
    if (!z->pow_on)
        return -1;
    return answer(z, modpow(z, out, base, e, e_len, m, m_len), &z->pow_on);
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

/* ---- attach ---- */

static void note(bc_zz *z, const char *text)
{
    size_t n = strlen(z->note), m = strlen(text);
    if (n + m + 1 > sizeof z->note)
        m = sizeof z->note - 1 - n;
    memcpy(z->note + n, text, m);
    z->note[n + m] = 0;
}

static const char *verdict(int st)
{
    return st == WRONG ? "wrong" : st == BC_ZZS_TIMEOUT ? "no answer" : st == BC_ZZS_BUSY ? "busy" : "refused";
}

static unsigned long us(uint64_t t) { return t > 999999999UL ? 999999999UL : (unsigned long)t; }

int bc_zz_attach(bc_zz *z, bc_kernels *k, const bc_zz_ops *ops,
                 uint64_t (*now_us)(void *), void *clk_ctx)
{
    uint64_t t0, a68 = 0, azz = 0;
    bc_bool base_ok = BC_FALSE, dead = BC_FALSE;
    char t[72];
    int st, base_st = BC_ZZS_OK;
    memset(z, 0, sizeof *z);
    z->ops = *ops;
    z->curve.ctx = z->pow.ctx = z->aead.ctx = z;
    z->curve.x25519 = hook_x25519;          /* Ed25519: NULL, the 68k does it */
    z->pow.name = "ZZ9000";
    z->pow.powmod = hook_powmod;
    z->aead.seal = hook_seal;
    note(z, "ZZ9000:");

    /* a card that does not answer one exam is not asked the others: each
     * question would cost its full timeout */
    if (ops->x25519 && !bc_hash_curve_hw()) {
        t0 = clock_of(now_us, clk_ctx);
        st = exam_x25519(z, &base_ok, &base_st);
        if (st == BC_ZZS_OK) {
            z->kx_on = BC_TRUE;
            z->base_on = base_ok;
            bc_hash_set_curve_hw(&z->curve);
            z->curve_set = BC_TRUE;
            sprintf(t, " X25519 %lu us%s;", us(clock_of(now_us, clk_ctx) - t0),
                    base_ok ? "" : " (public keys on the 68k)");
            dead = base_st == BC_ZZS_TIMEOUT;
        } else {
            sprintf(t, " X25519 %s, not used;", verdict(st));
            dead = st == BC_ZZS_TIMEOUT;
        }
        note(z, t);
    }
    if (ops->modpow && !k->modexp_hw && !k->powmod_hw && !dead) {
        t0 = clock_of(now_us, clk_ctx);
        st = exam_modpow(z);
        if (st == BC_ZZS_OK || st == BC_ZZS_BUSY) {
            z->pow_on = st == BC_ZZS_OK;
            z->pow_later = !z->pow_on;      /* busy now: the exam at the first pairing */
            k->powmod_hw = &z->pow;
            if (z->pow_on) sprintf(t, " SRP test %lu us;", us(clock_of(now_us, clk_ctx) - t0));
            else sprintf(t, " SRP: busy, asked again when pairing;");
        } else {
            sprintf(t, " SRP %s, not used;", verdict(st));
            dead = st == BC_ZZS_TIMEOUT;
        }
        note(z, t);
    }
    if (ops->seal && !k->aead_hw && !dead) {
        st = exam_aead(z, k, now_us, clk_ctx, &a68, &azz);
        if (st != BC_ZZS_OK) {
            sprintf(t, " ChaCha20-Poly1305 %s, not used;", verdict(st));
        } else {
            sprintf(t, " 8 packets 68k %lu us, card %lu us;", us(a68), us(azz));
            if (now_us && azz < a68) {      /* only when the trip pays off */
                z->aead_on = BC_TRUE;
                k->aead_hw = &z->aead;
            }
        }
        note(z, t);
    }
    st = (int)strlen(z->note);
    if (st > 0 && z->note[st - 1] == ';')
        z->note[st - 1] = 0;
    return bc_zz_use(z);
}

int bc_zz_use(const bc_zz *z)
{
    return (z->kx_on ? BC_ZZ_USE_X25519 : 0) | (z->pow_on || z->pow_later ? BC_ZZ_USE_POWMOD : 0) |
           (z->aead_on ? BC_ZZ_USE_AEAD : 0);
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
    z->kx_on = z->pow_on = z->pow_later = z->aead_on = BC_FALSE;
}

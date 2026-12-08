/* test_zzcrypto.c - the ZZ9000 crypto coprocessor against a stand-in card:
 * the exams at attach (right answers hook in, wrong ones do not), a
 * PowerPC that already sits there keeps its hooks, busy calls go to the
 * 68k for that call, failing calls switch the operation off, a low-order
 * peer is still refused, and SRP and the stream come out the same with
 * and without the card. */
#include "bc_test.h"
#include "../src/crypto/bc_zzcrypto.h"
#include "../src/crypto/bc_zz_kat.h"
#include "../src/crypto/bc_aead.h"
#include "../src/crypto/bc_bignum.h"
#include "../src/crypto/bc_srp.h"
#include "../src/crypto/bc_srp_group.h"
#include "../third_party/ed25519/src/x25519_raw.h"

enum { OK, WRONG, BUSY, FAULT, DECLINE, BUSY_TWICE };
static int mode_kx, mode_pow, mode_seal, calls_kx, calls_pow, calls_seal, pauses, unclamped;
static bc_kernels plain;                    /* the 68k's kernels, no coprocessor */

static int card_x25519(void *ctx, uint8_t out[32], const uint8_t scalar[32], const uint8_t point[32])
{
    uint8_t acc = 0;
    int i;
    (void)ctx;
    calls_kx++;
    if ((scalar[0] & 7) || (scalar[31] & 128) || !(scalar[31] & 64)) unclamped++;
    if (mode_kx == DECLINE) return BC_ZZS_DECLINE;
    if (mode_kx == BUSY) return BC_ZZS_BUSY;
    if (mode_kx == FAULT) return 7;             /* TIMEOUT */
    x25519_scalarmult(out, scalar, point);
    for (i = 0; i < 32; i++) acc |= out[i];
    if (!acc) return BC_ZZS_BAD_REQUEST;        /* the card refuses an all-zero secret */
    if (mode_kx == WRONG) out[5] ^= 1;
    return BC_ZZS_OK;
}

static int card_modpow(void *ctx, uint8_t *out, const uint8_t *base, const uint8_t *e, size_t e_len,
                       const uint8_t *m, size_t m_len)
{
    static uint32_t table[16 * BC_SRP_NW];
    static const uint32_t plain_one[BC_SRP_NW] = { 1 };
    uint32_t w[BC_SRP_NW], one[BC_SRP_NW], acc[BC_SRP_NW];
    (void)ctx; (void)m;
    calls_pow++;
    if (mode_pow == BUSY) return BC_ZZS_BUSY;
    if (mode_pow == BUSY_TWICE && calls_pow <= 2) return BC_ZZS_BUSY;
    if (mode_pow == FAULT) return 9;            /* IO_ERROR */
    if (m_len != 384) return BC_ZZS_BAD_REQUEST;
    bc_bn_from_be(w, BC_SRP_NW, base, 384);
    plain.mont_mul(w, w, bc_srp_R2, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW);
    plain.mont_mul(one, plain_one, bc_srp_R2, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW);
    bc_bn_modexp_mont(&plain, acc, w, e, e_len, bc_srp_N, BC_SRP_M0INV, one, BC_SRP_NW, table, NULL, NULL);
    plain.mont_mul(acc, acc, plain_one, bc_srp_N, BC_SRP_M0INV, BC_SRP_NW);
    bc_bn_to_be(out, acc, BC_SRP_NW);
    if (mode_pow == WRONG) out[100] ^= 1;
    return BC_ZZS_OK;
}

static int card_seal(void *ctx, const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad,
                     size_t aad_len, uint8_t *data, size_t len, uint8_t tag[16])
{
    bc_aead_packet p;
    (void)ctx;
    calls_seal++;
    if (mode_seal == BUSY) return BC_ZZS_BUSY;
    if (mode_seal == FAULT) return 7;
    memset(&p, 0, sizeof p);
    p.data = data; p.len = len; p.aad = aad; p.aad_len = aad_len; p.tag = tag;
    memcpy(p.nonce, nonce, 12);
    bc_aead_seal_batch(&plain, key, &p, 1);
    if (mode_seal == WRONG) tag[0] ^= 1;
    return BC_ZZS_OK;
}

/* a clock on which the card is quick: each read moves 100 us on, but only
 * 1 us when a card seal ran since the last read */
static uint64_t fake_now;
static uint64_t clk(void *ctx)
{
    static int last;
    (void)ctx;
    fake_now += calls_seal != last ? 1 : 100;
    last = calls_seal;
    return fake_now;
}

static void card_pause(void *ctx) { (void)ctx; pauses++; }

static const bc_zz_ops ops = { NULL, card_x25519, card_modpow, card_seal, card_pause };

static void srp_run(const bc_kernels *k, uint8_t A[384], uint8_t M1[64])
{
    static bc_srp s;
    uint8_t secret[32], B[384], salt[16];
    int i;
    for (i = 0; i < 32; i++) secret[i] = (uint8_t)(i * 13 + 7);
    for (i = 0; i < 16; i++) salt[i] = (uint8_t)(i * 5);
    for (i = 0; i < 384; i++) B[i] = (uint8_t)(i * 29 + 3);
    B[0] = 0x42;
    memset(&s, 0, sizeof s);
    bc_srp_start(&s, k, secret);
    memset(A, 0, 384);
    memcpy(A, s.A, 384);
    BC_CHECK(bc_srp_process(&s, "3939", salt, sizeof salt, B, sizeof B) == 0);
    memcpy(M1, s.M1, 64);
}

int main(void)
{
    static bc_zz z;
    bc_kernels k;
    uint8_t a1[32], peer[32], s_card[32], s_68k[32], zero[32];
    uint8_t A0[384], M0[64], A1[384], M1[64];
    int i, use;

    BC_CHECK(bc_kernels_select(&plain, BC_T_COUNT) == 0);
    k = plain;
    memset(zero, 0, 32);
    for (i = 0; i < 32; i++) { a1[i] = (uint8_t)(i + 1); peer[i] = (uint8_t)(200 - i); }
    peer[31] &= 127;
    bc_x25519_shared(s_68k, a1, peer);
    srp_run(&plain, A0, M0);

    {   /* the known answers themselves, against the 68k's code */
        uint8_t got[32], c1[32], e[BC_ZZ_KAT_EXP];
        static uint8_t b[384], n[384], pw[384];
        memcpy(c1, bc_zz_kat_priv, 32);
        BC_CHECK(bc_x25519_shared(got, c1, bc_zz_kat_peer) == 0 && !memcmp(got, bc_zz_kat_shared, 32));
        memcpy(c1, bc_zz_kat_priv, 32);
        bc_x25519_public(got, c1);
        BC_CHECK(!memcmp(got, bc_zz_kat_pub, 32));
        for (i = 0; i < 384; i++) b[i] = (uint8_t)(7 + i * 37 + (i >> 3));
        b[0] &= 0x7F;
        for (i = 0; i < BC_ZZ_KAT_EXP; i++) e[i] = (uint8_t)(55 + i * 37 + (i >> 3));
        bc_bn_to_be(n, bc_srp_N, BC_SRP_NW);
        BC_CHECK(card_modpow(NULL, pw, b, e, sizeof e, n, 384) == BC_ZZS_OK && !memcmp(pw, bc_zz_kat_pow, 384));
        calls_pow = 0;
    }

    /* a card that gets everything right, and is quick at the stream */
    use = bc_zz_attach(&z, &k, &ops, clk, NULL);
    BC_CHECK(use == (BC_ZZ_USE_X25519 | BC_ZZ_USE_POWMOD | BC_ZZ_USE_AEAD));
    BC_CHECK(z.base_on && bc_hash_curve_hw() == &z.curve && k.powmod_hw == &z.pow && k.aead_hw == &z.aead);
    BC_CHECK(unclamped == 0);               /* the RFC's private key went to the card clamped */
    BC_CHECK(calls_pow == 1 && strlen(z.note) < sizeof z.note);
    printf("# %s\n", z.note);
    calls_kx = 0;
    BC_CHECK(bc_x25519_shared(s_card, a1, peer) == 0 && !memcmp(s_card, s_68k, 32) && calls_kx == 1);
    {   /* a public key through the base point */
        uint8_t p1[32], p2[32], c1[32];
        memcpy(c1, a1, 32);
        bc_x25519_public(p1, c1);
        bc_zz_detach(&z, &k);
        memcpy(c1, a1, 32);
        bc_x25519_public(p2, c1);
        BC_CHECK(!memcmp(p1, p2, 32));
        use = bc_zz_attach(&z, &k, &ops, clk, NULL);
    }
    /* a low-order peer: the card refuses, the 68k gets zero, refused too */
    BC_CHECK(bc_x25519_shared(s_card, a1, zero) == -1 && z.kx_on);
    /* SRP with the card doing the exponentiations: the same A and M1 */
    calls_pow = 0;
    srp_run(&k, A1, M1);
    BC_CHECK(calls_pow == 3 && !memcmp(A0, A1, 384) && !memcmp(M0, M1, 64));
    /* the stream: the same bytes as the 68k's */
    {
        uint8_t key[32], d1[1500], d2[1500], aad[8];
        bc_aead_packet p;
        for (i = 0; i < 32; i++) key[i] = (uint8_t)i;
        for (i = 0; i < 8; i++) aad[i] = (uint8_t)(i * 3);
        for (i = 0; i < 1400; i++) d1[i] = d2[i] = (uint8_t)(i * 7);
        memset(&p, 0, sizeof p);
        p.data = d1; p.len = 1400; p.aad = aad; p.aad_len = 8; p.tag = d1 + 1400;
        calls_seal = 0;
        bc_aead_seal_batch(&k, key, &p, 1);
        BC_CHECK(calls_seal == 1);
        p.data = d2; p.tag = d2 + 1400;
        bc_aead_seal_batch(&plain, key, &p, 1);
        BC_CHECK(!memcmp(d1, d2, 1416));
        /* a card that stops answering: this packet and all after on the 68k */
        mode_seal = FAULT;
        for (i = 0; i < 1400; i++) d1[i] = d2[i] = (uint8_t)(i * 5);
        p.data = d1; p.tag = d1 + 1400;
        bc_aead_seal_batch(&k, key, &p, 1);
        p.data = d2; p.tag = d2 + 1400;
        bc_aead_seal_batch(&plain, key, &p, 1);
        BC_CHECK(!memcmp(d1, d2, 1416) && !z.aead_on && z.faults == 1);
        BC_CHECK(bc_zz_use(&z) == (BC_ZZ_USE_X25519 | BC_ZZ_USE_POWMOD));
        mode_seal = OK;
    }
    /* busy: that call on the 68k, the card stays in; an exponentiation is
     * asked for five times with a pause between */
    mode_kx = BUSY; mode_pow = BUSY;
    BC_CHECK(bc_x25519_shared(s_card, a1, peer) == 0 && !memcmp(s_card, s_68k, 32) && z.kx_on);
    calls_pow = pauses = 0;
    srp_run(&k, A1, M1);
    BC_CHECK(!memcmp(A0, A1, 384) && !memcmp(M0, M1, 64) && z.pow_on);
    BC_CHECK(calls_pow == 15 && pauses == 12);
    /* busy twice, then free: the card does it after all */
    mode_pow = BUSY_TWICE;
    calls_pow = 0;
    srp_run(&k, A1, M1);
    BC_CHECK(!memcmp(A0, A1, 384) && !memcmp(M0, M1, 64) && calls_pow == 5);
    /* the host declines (another task, too big): the 68k, nothing switched off */
    mode_kx = DECLINE;
    BC_CHECK(bc_x25519_shared(s_card, a1, peer) == 0 && !memcmp(s_card, s_68k, 32) && z.kx_on);
    /* a failing card: off for the rest of the run, results still right */
    mode_kx = FAULT; mode_pow = FAULT;
    BC_CHECK(bc_x25519_shared(s_card, a1, peer) == 0 && !memcmp(s_card, s_68k, 32) && !z.kx_on);
    calls_kx = 0;
    BC_CHECK(bc_x25519_shared(s_card, a1, peer) == 0 && calls_kx == 0);
    srp_run(&k, A1, M1);
    BC_CHECK(!memcmp(A0, A1, 384) && !memcmp(M0, M1, 64) && !z.pow_on);
    bc_zz_detach(&z, &k);
    BC_CHECK(bc_hash_curve_hw() == NULL && !k.powmod_hw && !k.aead_hw);

    /* wrong answers at the exam: nothing hooked in */
    mode_kx = WRONG; mode_pow = WRONG; mode_seal = WRONG;
    BC_CHECK(bc_zz_attach(&z, &k, &ops, clk, NULL) == 0);
    BC_CHECK(bc_hash_curve_hw() == NULL && !k.powmod_hw && !k.aead_hw);
    printf("# %s\n", z.note);
    /* busy at the exam (an ARM app holds core 1): the SRP exam sits at the
     * first pairing instead */
    mode_kx = OK; mode_pow = BUSY; mode_seal = OK;
    BC_CHECK(bc_zz_attach(&z, &k, &ops, NULL, NULL) == (BC_ZZ_USE_X25519 | BC_ZZ_USE_POWMOD));   /* no clock: no race */
    BC_CHECK(z.pow_later && !z.pow_on && k.powmod_hw == &z.pow);
    srp_run(&k, A1, M1);                    /* still busy: the 68k, and asked again next time */
    BC_CHECK(!memcmp(A0, A1, 384) && !memcmp(M0, M1, 64) && z.pow_later);
    mode_pow = OK;
    calls_pow = 0;
    srp_run(&k, A1, M1);                    /* free: one exam, then the three of SRP */
    BC_CHECK(!memcmp(A0, A1, 384) && !memcmp(M0, M1, 64) && z.pow_on && !z.pow_later && calls_pow == 4);
    bc_zz_detach(&z, &k);
    /* ... and a card that then gets the exam wrong stays out */
    mode_pow = BUSY;
    bc_zz_attach(&z, &k, &ops, NULL, NULL);
    mode_pow = WRONG;
    srp_run(&k, A1, M1);
    BC_CHECK(!memcmp(A0, A1, 384) && !memcmp(M0, M1, 64) && !z.pow_on && !z.pow_later);
    BC_CHECK(bc_zz_use(&z) == BC_ZZ_USE_X25519);
    bc_zz_detach(&z, &k);
    /* a card that does not answer the first exam is not asked the others */
    mode_kx = FAULT; mode_pow = OK;
    calls_kx = calls_pow = calls_seal = 0;
    BC_CHECK(bc_zz_attach(&z, &k, &ops, clk, NULL) == 0);
    BC_CHECK(calls_kx == 1 && calls_pow == 0 && calls_seal == 0);
    printf("# %s\n", z.note);
    bc_zz_detach(&z, &k);
    /* the stream's exam stops at the first refusal */
    mode_kx = OK; mode_seal = FAULT;
    calls_seal = 0;
    BC_CHECK(bc_zz_attach(&z, &k, &ops, clk, NULL) == (BC_ZZ_USE_X25519 | BC_ZZ_USE_POWMOD) && calls_seal == 1);
    bc_zz_detach(&z, &k);
    mode_seal = OK;
    /* a PowerPC sits there already: its hooks stay */
    {
        static bc_curve_hw other;
        static bc_modexp_hw mx;
        static bc_aead_hw ax;
        mode_pow = OK;
        bc_hash_set_curve_hw(&other);
        k.modexp_hw = &mx;
        k.aead_hw = &ax;
        BC_CHECK(bc_zz_attach(&z, &k, &ops, clk, NULL) == 0);
        BC_CHECK(bc_hash_curve_hw() == &other && k.modexp_hw == &mx && k.aead_hw == &ax && !k.powmod_hw);
        bc_zz_detach(&z, &k);
        BC_CHECK(bc_hash_curve_hw() == &other);
        bc_hash_set_curve_hw(NULL);
    }
    return bc_test_done();
}

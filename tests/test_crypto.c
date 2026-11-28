/* test_crypto.c - the audio cipher gauntlet: ChaCha20, Poly1305 and the AEAD
 * against vectors made by an independent implementation (tools/gen_vectors.py).
 * Every kernel runs the same course, the 68020/68040 asm ones included on the
 * Amiga, because a fast kernel that is wrong is just noise. */
#include "bc_test.h"
#include "../src/crypto/bc_aead.h"
#include "../src/crypto/bc_crypto_ref.h"
#include "vectors_crypto.h"

#define N(a) (int)(sizeof(a) / sizeof((a)[0]))

static bc_kernels k;
static uint8_t buf[2048], buf2[2048];

/* the selected kernel set against the keystream vectors */
static void test_chacha(void)
{
    int i, j, ok = 1;
    for (i = 0; i < N(cc_cases); i++) {
        uint32_t kw[8];
        for (j = 0; j < 8; j++)
            kw[j] = bc_get_le32(cc_cases[i].key + 4 * j);
        k.chacha20_blocks(buf, kw, cc_cases[i].nonce, cc_cases[i].ctr, (size_t)cc_cases[i].n);
        if (memcmp(buf, cc_cases[i].out, (size_t)(64 * cc_cases[i].n)))
            ok = 0;
    }
    BC_CHECK(ok);
}

#ifdef BC_AMIGA
void bc_chacha20_blocks_020(uint8_t *, const uint32_t *, const uint8_t *, uint32_t, size_t);
void bc_chacha20_blocks_040(uint8_t *, const uint32_t *, const uint8_t *, uint32_t, size_t);
void bc_poly1305_blocks_020(uint32_t *, const uint32_t *, const uint8_t *, size_t, uint32_t);
#endif

/* one Poly1305 block function swapped into a copy of the kernel set */
static int poly_variant_ok(void (*f)(uint32_t *, const uint32_t *, const uint8_t *, size_t, uint32_t))
{
    bc_kernels kk = k;
    int i, ok = 1;
    kk.poly1305_blocks = f;
    for (i = 0; i < N(pm_cases); i++) {
        bc_poly1305 p;
        uint8_t tag[16];
        bc_poly1305_init(&p, &kk, pm_cases[i].key);
        bc_poly1305_update(&p, pm_cases[i].msg, (size_t)pm_cases[i].len);
        bc_poly1305_final(&p, tag);
        if (memcmp(tag, pm_cases[i].tag, 16)) ok = 0;
    }
    return ok;
}

/* every implementation against the same vectors, also at an odd address */
static int chacha_variant_ok(void (*f)(uint8_t *, const uint32_t *, const uint8_t *, uint32_t, size_t))
{
    int i, j, ok = 1;
    for (i = 0; i < N(cc_cases); i++) {
        uint32_t kw[8];
        for (j = 0; j < 8; j++)
            kw[j] = bc_get_le32(cc_cases[i].key + 4 * j);
        f(buf + 1, kw, cc_cases[i].nonce, cc_cases[i].ctr, (size_t)cc_cases[i].n);
        if (memcmp(buf + 1, cc_cases[i].out, (size_t)(64 * cc_cases[i].n)))
            ok = 0;
    }
    return ok;
}

/* Poly1305 tags in one go and in odd pieces (a third, one byte, the rest) */
static void test_poly(void)
{
    int i, ok = 1, split_ok = 1;
    for (i = 0; i < N(pm_cases); i++) {
        bc_poly1305 p;
        uint8_t tag[16];
        int len = pm_cases[i].len, a = len / 3;
        bc_poly1305_init(&p, &k, pm_cases[i].key);
        bc_poly1305_update(&p, pm_cases[i].msg, (size_t)len);
        bc_poly1305_final(&p, tag);
        if (memcmp(tag, pm_cases[i].tag, 16)) ok = 0;
        /* the same in odd pieces */
        bc_poly1305_init(&p, &k, pm_cases[i].key);
        bc_poly1305_update(&p, pm_cases[i].msg, (size_t)a);
        bc_poly1305_update(&p, pm_cases[i].msg + a, 1 > len - a ? (size_t)(len - a) : 1);
        if (len - a > 1)
            bc_poly1305_update(&p, pm_cases[i].msg + a + 1, (size_t)(len - a - 1));
        bc_poly1305_final(&p, tag);
        if (memcmp(tag, pm_cases[i].tag, 16)) split_ok = 0;
    }
    BC_CHECK(ok);
    BC_CHECK(split_ok);
}

/* seal, open, the batch path for audio packets, and a flipped tag bit that
 * must be refused */
static void test_aead(void)
{
    int i, seal_ok = 1, open_ok = 1, batch_ok = 1, reject_ok = 1;
    for (i = 0; i < N(ad_cases); i++) {
        size_t len = (size_t)ad_cases[i].len;
        bc_aead_packet p;

        bc_aead_seal(&k, ad_cases[i].key, ad_cases[i].nonce, ad_cases[i].aad,
                     (size_t)ad_cases[i].aad_len, ad_cases[i].pt, len, buf);
        if (memcmp(buf, ad_cases[i].ct, len + 16)) seal_ok = 0;

        if (bc_aead_open1(&k, ad_cases[i].key, ad_cases[i].nonce, ad_cases[i].aad,
                          (size_t)ad_cases[i].aad_len, ad_cases[i].ct, len, buf2) ||
            memcmp(buf2, ad_cases[i].pt, len)) open_ok = 0;

        memcpy(buf, ad_cases[i].pt, len);
        p.data = buf; p.len = len; p.aad = ad_cases[i].aad;
        p.aad_len = (size_t)ad_cases[i].aad_len; p.tag = buf2;
        memcpy(p.nonce, ad_cases[i].nonce, 12);
        bc_aead_seal_batch(&k, ad_cases[i].key, &p, 1);
        if (memcmp(buf, ad_cases[i].ct, len) || memcmp(buf2, ad_cases[i].ct + len, 16))
            batch_ok = 0;
        if (bc_aead_open(&k, ad_cases[i].key, &p) || memcmp(buf, ad_cases[i].pt, len))
            batch_ok = 0;

        memcpy(buf, ad_cases[i].ct, len + 16);
        buf[len] ^= 1;                         /* flip one tag bit */
        if (bc_aead_open1(&k, ad_cases[i].key, ad_cases[i].nonce, ad_cases[i].aad,
                          (size_t)ad_cases[i].aad_len, buf, len, buf2) == 0) reject_ok = 0;
    }
    BC_CHECK(seal_ok);
    BC_CHECK(open_ok);
    BC_CHECK(batch_ok);
    BC_CHECK(reject_ok);
}

/* the two 12-byte nonce shapes: 4 zero bytes plus a little-endian counter,
 * and 4 zero bytes plus an 8-character label */
static void test_nonce(void)
{
    uint8_t n[12];
    bc_nonce_counter(n, 0, 0x01020304UL);
    BC_CHECK(n[0] == 0 && n[3] == 0 && n[4] == 4 && n[7] == 1 && n[8] == 0);
    bc_nonce_label(n, "PV-Msg02");
    BC_CHECK(n[3] == 0 && n[4] == 'P' && n[11] == '2');
}

int main(void)
{
    BC_CHECK(bc_kernels_select(&k, BC_T_COUNT) == 0);
    test_chacha();
    BC_CHECK(chacha_variant_ok(bc_chacha20_blocks_c));
#ifdef BC_AMIGA
    BC_CHECK(chacha_variant_ok(bc_chacha20_blocks_020));
    BC_CHECK(chacha_variant_ok(bc_chacha20_blocks_040));
    BC_CHECK(poly_variant_ok(bc_poly1305_blocks_020));
#endif
    BC_CHECK(poly_variant_ok(bc_poly1305_blocks_c));
    BC_CHECK(poly_variant_ok(bc_poly1305_blocks_n));
    test_poly();
    test_aead();
    test_nonce();
    return bc_test_done();
}

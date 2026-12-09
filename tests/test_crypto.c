/* test_crypto.c - the audio cipher gauntlet: ChaCha20, Poly1305 and the AEAD
 * against vectors made by an independent implementation (tools/gen_vectors.py).
 * Every kernel runs the same course, the 68020/68040 asm ones included on the
 * Amiga, because a fast kernel that is wrong is just noise. */
#include "bc_test.h"
#include "../src/crypto/bc_aesgcm.h"
#include "../src/crypto/bc_aead.h"
#include "../src/crypto/bc_crypto_ref.h"
#include "../src/crypto/bc_rsa.h"
#include "vectors_crypto.h"
#include "vectors_rsa.h"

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

static void unhex(uint8_t *out, const char *h)
{
    for (; h[0] && h[1]; h += 2) {
        unsigned v;
        sscanf(h, "%2x", &v);
        *out++ = (uint8_t)v;
    }
}

/* AES-128 (FIPS 197, appendix C.1) and GCM (the test cases 1, 2 and 4 of
 * McGrew and Viega's specification, the ones NIST took over) */
static void test_aesgcm(void)
{
    static const char *const kat[][6] = {
        /* key, nonce, aad, plaintext, ciphertext, tag */
        { "00000000000000000000000000000000", "000000000000000000000000", "", "", "",
          "58e2fccefa7e3061367f1d57a4e7455a" },
        { "00000000000000000000000000000000", "000000000000000000000000", "",
          "00000000000000000000000000000000", "0388dace60b6a392f328c2b971b2fe78",
          "ab6e47d42cec13bdf53a67b21257bddf" },
        { "feffe9928665731c6d6a8f9467308308", "cafebabefacedbaddecaf888",
          "feedfacedeadbeeffeedfacedeadbeefabaddad2",
          "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
          "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39",
          "42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e"
          "21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091",
          "5bc94fbc3221a5db94fae95ae7121a47" }
    };
    bc_aesgcm g;
    uint8_t key[16], nonce[12], aad[32], pt[64], want[80], got[80], back[64];
    size_t i;
    unhex(key, "000102030405060708090a0b0c0d0e0f");
    unhex(pt, "00112233445566778899aabbccddeeff");
    unhex(want, "69c4e0d86a7b0430d8cdb78070b4c55a");
    bc_aesgcm_init(&g, key);
    bc_aes128_encrypt(&g, pt, got);
    BC_CHECK(!memcmp(got, want, 16));
    for (i = 0; i < sizeof kat / sizeof kat[0]; i++) {
        size_t al = strlen(kat[i][2]) / 2, n = strlen(kat[i][3]) / 2;
        unhex(key, kat[i][0]); unhex(nonce, kat[i][1]); unhex(aad, kat[i][2]); unhex(pt, kat[i][3]);
        unhex(want, kat[i][4]); unhex(want + n, kat[i][5]);
        bc_aesgcm_init(&g, key);
        bc_aesgcm_seal(&g, nonce, aad, al, pt, n, got);
        BC_CHECK(!memcmp(got, want, n + 16));
        BC_CHECK(bc_aesgcm_open(&g, nonce, aad, al, got, n, back) == 0 && !memcmp(back, pt, n));
        got[n + 3] ^= 1;                        /* a spoilt tag, spoilt data, spoilt aad */
        BC_CHECK(bc_aesgcm_open(&g, nonce, aad, al, got, n, back) == -1);
        got[n + 3] ^= 1;
        if (n) {
            got[0] ^= 0x80;
            BC_CHECK(bc_aesgcm_open(&g, nonce, aad, al, got, n, back) == -1);
            got[0] ^= 0x80;
        }
        if (al) {
            aad[al - 1] ^= 1;
            BC_CHECK(bc_aesgcm_open(&g, nonce, aad, al, got, n, back) == -1);
        }
    }
    {   /* in place, and every length around the block edges */
        uint8_t buf[48 + 16], ref[48];
        size_t n;
        int ok = 1;
        for (n = 0; n <= 48; n++) {
            for (i = 0; i < n; i++) buf[i] = ref[i] = (uint8_t)(i * 7 + n);
            bc_aesgcm_seal(&g, nonce, aad, n % 20, buf, n, buf);
            if (n && !memcmp(buf, ref, n)) ok = 0;
            if (bc_aesgcm_open(&g, nonce, aad, n % 20, buf, n, buf) != 0 || memcmp(buf, ref, n)) ok = 0;
        }
        BC_CHECK(ok);
    }
}

/* RSA for TLS's RSA key exchange: the key out of a certificate (an EC one
 * and a cut one refused), the public operation from 1024 to 3072 bits,
 * and PKCS#1 v1.5 with a fixed seed */
static void test_rsa(void)
{
    static uint8_t der[1024], a[512], b[512], c[512];
    bc_rsa_pub pk;
    size_t i, l = strlen(rsa_cert) / 2;
    int ok = 1;
    unhex(der, rsa_cert);
    BC_CHECK(bc_rsa_from_cert(&pk, der, l) == 0);
    unhex(a, rsa_cert_n);
    BC_CHECK(pk.nlen == strlen(rsa_cert_n) / 2 && !memcmp(pk.n, a, pk.nlen) && pk.e == rsa_cert_e);
    BC_CHECK(bc_rsa_from_cert(&pk, der, l - 40) == -1);
    unhex(der, rsa_ec_cert);
    BC_CHECK(bc_rsa_from_cert(&pk, der, strlen(rsa_ec_cert) / 2) == -1);
    for (i = 0; i < N(rsa_kat); i++) {
        memset(&pk, 0, sizeof pk);
        pk.nlen = strlen(rsa_kat[i].n) / 2;
        unhex(pk.n, rsa_kat[i].n);
        pk.e = (uint32_t)rsa_kat[i].e;
        unhex(a, rsa_kat[i].base);
        unhex(b, rsa_kat[i].out);
        bc_rsa_public(&k, &pk, c, a);
        if (memcmp(b, c, pk.nlen)) ok = 0;
    }
    BC_CHECK(ok);
    unhex(der, rsa_cert);
    bc_rsa_from_cert(&pk, der, l);
    unhex(a, rsa_pkcs_seed);
    unhex(b, rsa_pkcs_msg);
    BC_CHECK(bc_rsa_encrypt(&k, &pk, c, b, 48, a) == 0);
    unhex(b, rsa_pkcs_out);
    BC_CHECK(!memcmp(b, c, pk.nlen));
    BC_CHECK(bc_rsa_encrypt(&k, &pk, c, b, pk.nlen - 10, a) == -1);    /* too long for the padding */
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
    test_aesgcm();
    test_rsa();
    test_nonce();
    return bc_test_done();
}

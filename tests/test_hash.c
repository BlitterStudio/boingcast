/* test_hash.c - the crypto primitives versus the reference: SHA-512, HMAC,
 * HKDF, X25519, Ed25519 against vectors made by pyca/cryptography and hashlib
 * (tools/gen_vectors.py). One bit off and the pairing is dead. */
#include "bc_test.h"
#include "../src/crypto/bc_hash.h"
#include "vectors_hash.h"

#define N(a) (int)(sizeof(a) / sizeof((a)[0]))

int main(void)
{
    uint8_t out[256], priv[32], pub[32];
    int i, ok;

    for (ok = 1, i = 0; i < N(sh_cases); i++) {
        bc_sha512(sh_cases[i].msg, (size_t)sh_cases[i].len, out);
        if (memcmp(out, sh_cases[i].out, 64)) ok = 0;
    }
    BC_CHECK(ok);
    for (ok = 1, i = 0; i < N(sh_cases); i++) {        /* streaming, in two parts */
        bc_sha512_ctx c;
        size_t a = (size_t)sh_cases[i].len / 2;
        bc_sha512_init(&c);
        bc_sha512_update(&c, sh_cases[i].msg, a);
        bc_sha512_update(&c, sh_cases[i].msg + a, (size_t)sh_cases[i].len - a);
        bc_sha512_final(&c, out);
        if (memcmp(out, sh_cases[i].out, 64)) ok = 0;
    }
    BC_CHECK(ok);
    for (ok = 1, i = 0; i < N(hm_cases); i++) {
        bc_hmac_sha512(hm_cases[i].key, (size_t)hm_cases[i].key_len,
                       hm_cases[i].msg, (size_t)hm_cases[i].len, out);
        if (memcmp(out, hm_cases[i].out, 64)) ok = 0;
    }
    BC_CHECK(ok);
    for (ok = 1, i = 0; i < N(hk_cases); i++) {
        bc_hkdf_sha512(hk_cases[i].salt, hk_cases[i].info, hk_cases[i].ikm,
                       (size_t)hk_cases[i].ikm_len, out, (size_t)hk_cases[i].out_len);
        if (memcmp(out, hk_cases[i].out, (size_t)hk_cases[i].out_len)) ok = 0;
    }
    BC_CHECK(ok);
    for (ok = 1, i = 0; i < N(x_cases); i++) {
        memcpy(priv, x_cases[i].priv, 32);
        bc_x25519_public(pub, priv);
        if (memcmp(pub, x_cases[i].pub, 32)) ok = 0;
        if (bc_x25519_shared(out, priv, x_cases[i].peer) || memcmp(out, x_cases[i].shared, 32)) ok = 0;
    }
    BC_CHECK(ok);
    memset(pub, 0, 32);                                  /* low-order point: rejected */
    BC_CHECK(bc_x25519_shared(out, priv, pub) == -1);
    for (ok = 1, i = 0; i < N(ed_cases); i++) {
        bc_ed25519_public(pub, ed_cases[i].seed);
        if (memcmp(pub, ed_cases[i].pub, 32)) ok = 0;
        bc_ed25519_sign(out, ed_cases[i].seed, ed_cases[i].msg, (size_t)ed_cases[i].len);
        if (memcmp(out, ed_cases[i].sig, 64)) ok = 0;
        if (bc_ed25519_verify(ed_cases[i].sig, pub, ed_cases[i].msg, (size_t)ed_cases[i].len)) ok = 0;
        out[0] ^= 1;
        if (bc_ed25519_verify(out, pub, ed_cases[i].msg, (size_t)ed_cases[i].len) == 0) ok = 0;
    }
    BC_CHECK(ok);
    return bc_test_done();
}

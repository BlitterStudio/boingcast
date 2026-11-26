/* bc_hash.c - SHA-512 family and curve wrappers.
 * SHA-512 and the curves come from orlp/ed25519 (zlib; its sha512.c is from
 * LibTomCrypt, public domain), vendored under third_party/ed25519. */
#include <string.h>
#include "bc_hash.h"
#include "bc_crypto_ref.h"
#include "../../third_party/ed25519/src/ed25519.h"
#include "../../third_party/ed25519/src/sha512.h"
#include "../../third_party/ed25519/src/x25519_raw.h"

void bc_sha512_init(bc_sha512_ctx *c) { sha512_init((sha512_context *)c); }
void bc_sha512_update(bc_sha512_ctx *c, const uint8_t *m, size_t len)
{
    sha512_update((sha512_context *)c, m, len);
}
void bc_sha512_final(bc_sha512_ctx *c, uint8_t out[64]) { sha512_final((sha512_context *)c, out); }
void bc_sha512(const uint8_t *m, size_t len, uint8_t out[64]) { sha512(m, len, out); }

void bc_hmac_sha512(const uint8_t *key, size_t key_len,
                    const uint8_t *m, size_t len, uint8_t out[64])
{
    uint8_t k[128], pad[128], inner[64];
    bc_sha512_ctx c;
    int i;

    memset(k, 0, sizeof k);
    if (key_len > 128)
        bc_sha512(key, key_len, k);
    else if (key_len)
        memcpy(k, key, key_len);
    for (i = 0; i < 128; i++) pad[i] = (uint8_t)(k[i] ^ 0x36);
    bc_sha512_init(&c);
    bc_sha512_update(&c, pad, 128);
    bc_sha512_update(&c, m, len);
    bc_sha512_final(&c, inner);
    for (i = 0; i < 128; i++) pad[i] = (uint8_t)(k[i] ^ 0x5c);
    bc_sha512_init(&c);
    bc_sha512_update(&c, pad, 128);
    bc_sha512_update(&c, inner, 64);
    bc_sha512_final(&c, out);
    bc_wipe(k, sizeof k);
    bc_wipe(pad, sizeof pad);
    bc_wipe(inner, sizeof inner);
}

void bc_hkdf_sha512(const char *salt, const char *info,
                    const uint8_t *ikm, size_t ikm_len,
                    uint8_t *out, size_t out_len)
{
    uint8_t prk[64], t[64 + 256 + 1], block[64];
    size_t info_len = strlen(info), done = 0, tlen = 0;
    uint8_t n = 1;

    bc_hmac_sha512((const uint8_t *)salt, strlen(salt), ikm, ikm_len, prk);
    while (done < out_len) {
        size_t take;
        /* T(n) = HMAC(PRK, T(n-1) | info | n); info is short (<= 256) */
        if (tlen)
            memcpy(t, block, 64);
        memcpy(t + tlen, info, info_len);
        t[tlen + info_len] = n++;
        bc_hmac_sha512(prk, 64, t, tlen + info_len + 1, block);
        tlen = 64;
        take = out_len - done < 64 ? out_len - done : 64;
        memcpy(out + done, block, take);
        done += take;
    }
    bc_wipe(prk, sizeof prk);
    bc_wipe(t, sizeof t);
    bc_wipe(block, sizeof block);
}

void bc_x25519_public(uint8_t pub[32], uint8_t priv[32])
{
    priv[0] &= 248;
    priv[31] &= 127;
    priv[31] |= 64;
    x25519_base(pub, priv);
}

int bc_x25519_shared(uint8_t out[32], const uint8_t priv[32], const uint8_t peer[32])
{
    uint8_t acc = 0;
    int i;
    x25519_scalarmult(out, priv, peer);
    for (i = 0; i < 32; i++)
        acc |= out[i];
    return acc ? 0 : -1;
}

void bc_ed25519_public(uint8_t pub[32], const uint8_t seed[32])
{
    uint8_t priv[64];
    ed25519_create_keypair(pub, priv, seed);
    bc_wipe(priv, sizeof priv);
}

void bc_ed25519_sign(uint8_t sig[64], const uint8_t seed[32],
                     const uint8_t *m, size_t len)
{
    uint8_t pub[32], priv[64];
    ed25519_create_keypair(pub, priv, seed);
    ed25519_sign(sig, m, len, pub, priv);
    bc_wipe(priv, sizeof priv);
}

int bc_ed25519_verify(const uint8_t sig[64], const uint8_t pub[32],
                      const uint8_t *m, size_t len)
{
    return ed25519_verify(sig, m, len, pub) ? 0 : -1;
}

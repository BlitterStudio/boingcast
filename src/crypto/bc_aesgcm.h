/* bc_aesgcm.h - AES-128-GCM (FIPS 197, NIST SP 800-38D) for the second
 * TLS cipher suite of the Google Cast channel: receivers built on Windows'
 * own TLS do not offer ChaCha20-Poly1305 with TLS 1.2.
 *
 * Small rather than fast: no big tables, the field multiplication bit by
 * bit. It seals a few hundred bytes of JSON now and then, never the sound
 * (the Cast stream itself travels as plain HTTP). */
#ifndef BC_AESGCM_H
#define BC_AESGCM_H

#include "../core/bc_types.h"

typedef struct bc_aesgcm {
    uint8_t rk[176];                /* the eleven round keys */
    uint32_t h[4];                  /* the hash key, E(K, 0) */
} bc_aesgcm;

void bc_aesgcm_init(bc_aesgcm *g, const uint8_t key[16]);
/* out: n bytes of ciphertext, then the 16-byte tag; out may be pt */
void bc_aesgcm_seal(const bc_aesgcm *g, const uint8_t nonce[12], const uint8_t *aad, size_t aad_len,
                    const uint8_t *pt, size_t n, uint8_t *out);
/* ct: n bytes followed by the tag. 0 and the plaintext in out (may be ct),
 * or -1 with out untouched when the tag does not fit. */
int bc_aesgcm_open(const bc_aesgcm *g, const uint8_t nonce[12], const uint8_t *aad, size_t aad_len,
                   const uint8_t *ct, size_t n, uint8_t *out);
/* one block, for the tests */
void bc_aes128_encrypt(const bc_aesgcm *g, const uint8_t in[16], uint8_t out[16]);

#endif

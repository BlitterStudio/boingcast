/* bc_sha256.h - SHA-256, HMAC-SHA256 and the TLS 1.2 PRF (P_SHA256).
 *
 * The hash half of the Cast channel's TLS. */
#ifndef BC_SHA256_H
#define BC_SHA256_H

#include "../core/bc_types.h"

typedef struct bc_sha256_ctx {
    uint32_t st[8];
    uint32_t len;               /* message length in bytes (< 4 GB) */
    size_t used;
    uint8_t buf[64];
} bc_sha256_ctx;

void bc_sha256_init(bc_sha256_ctx *c);
void bc_sha256_update(bc_sha256_ctx *c, const uint8_t *m, size_t len);
void bc_sha256_final(bc_sha256_ctx *c, uint8_t out[32]);
void bc_sha256(const uint8_t *m, size_t len, uint8_t out[32]);
void bc_hmac_sha256(const uint8_t *key, size_t key_len, const uint8_t *m, size_t len, uint8_t out[32]);
/* PRF(secret, label, seed) of RFC 5246 with SHA-256 */
void bc_tls_prf(const uint8_t *secret, size_t slen, const char *label,
                const uint8_t *seed, size_t seed_len, uint8_t *out, size_t out_len);

#endif

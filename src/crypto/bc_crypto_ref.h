/* bc_crypto_ref.h - C reference kernels and the Poly1305 stream state.
 *
 * The portable baseline every asm and coprocessor kernel must match bit for
 * bit, plus the small helpers the AEAD layer leans on. */
#ifndef BC_CRYPTO_REF_H
#define BC_CRYPTO_REF_H

#include "bc_dispatch.h"

void bc_chacha20_blocks_c(uint8_t *out, const uint32_t key[8],
                          const uint8_t nonce[12], uint32_t counter, size_t n);
void bc_poly1305_blocks_c(uint32_t h[5], const uint32_t r[5],
                          const uint8_t *m, size_t n, uint32_t hibit);

/* 32-bit-product variants for the 68060 (bc_narrow.c). */
void bc_poly1305_blocks_n(uint32_t h[5], const uint32_t r[5],
                          const uint8_t *m, size_t n, uint32_t hibit);

/* Poly1305 streaming state: accumulator h, clamped r (both 5 x 26-bit
 * limbs), the final pad s, and a partial 16-byte block in buf. */
typedef struct bc_poly1305 {
    const bc_kernels *k;
    uint32_t h[5], r[5], pad[4];
    uint8_t buf[16];
    size_t used;
} bc_poly1305;

void bc_poly1305_init(bc_poly1305 *p, const bc_kernels *k, const uint8_t key[32]);
void bc_poly1305_update(bc_poly1305 *p, const uint8_t *m, size_t len);
void bc_poly1305_pad16(bc_poly1305 *p);
void bc_poly1305_final(bc_poly1305 *p, uint8_t tag[16]);

/* Compare in constant time; 0 if equal. */
int bc_ct_compare(const uint8_t *a, const uint8_t *b, size_t n);
/* Overwrite secrets. Leave no key on the stack for the next task to find. */
void bc_wipe(void *p, size_t n);

#endif

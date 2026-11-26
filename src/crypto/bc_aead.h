/* bc_aead.h - ChaCha20-Poly1305 as AirPlay 2 uses it, in batches.
 *
 * Nonce: 4 zero bytes + an 8-byte little-endian counter (audio: from the
 * RTP sequence). The API takes several packets at once so a target may
 * interleave them and make the keystream ahead of time.
 */
#ifndef BC_AEAD_H
#define BC_AEAD_H

#include "bc_dispatch.h"

typedef struct bc_aead_packet {
    uint8_t *data;          /* plaintext in, ciphertext out (in place) */
    size_t len;
    const uint8_t *aad;
    size_t aad_len;
    uint8_t nonce[8];       /* low 8 bytes of the 12-byte nonce */
    uint8_t *tag;           /* 16 bytes written here */
} bc_aead_packet;

void bc_aead_seal_batch(const bc_kernels *k, const uint8_t key[32],
                        bc_aead_packet *p, size_t n);

/* Returns 0 if the tag verifies (data then holds the plaintext), -1 if not
 * (data is left as it was). */
int bc_aead_open(const bc_kernels *k, const uint8_t key[32],
                 bc_aead_packet *p);

#endif

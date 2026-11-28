/* bc_aead.h - ChaCha20-Poly1305 as AirPlay 2 uses it, in batches.
 *
 * Nonces are the 12-byte IETF form. AirPlay uses 4 zero bytes and then
 * either an 8-byte little-endian counter (channels, audio) or an 8-byte
 * ASCII label (pairing messages, "PS-Msg05"). The API takes several packets
 * at once so a target may interleave them and make the keystream ahead:
 * keep the pipeline full, never let the CPU idle between packets.
 */
#ifndef BC_AEAD_H
#define BC_AEAD_H

#include "bc_dispatch.h"

typedef struct bc_aead_packet {
    uint8_t *data;          /* plaintext in, ciphertext out (in place) */
    size_t len;
    const uint8_t *aad;
    size_t aad_len;
    uint8_t nonce[12];
    uint8_t *tag;           /* 16 bytes written here */
} bc_aead_packet;

void bc_aead_seal_batch(const bc_kernels *k, const uint8_t key[32],
                        bc_aead_packet *p, size_t n);

/* Returns 0 if the tag verifies (data then holds the plaintext), -1 if not
 * (data is left as it was). */
int bc_aead_open(const bc_kernels *k, const uint8_t key[32],
                 bc_aead_packet *p);

/* 4 zero bytes + 8-byte little-endian counter. */
void bc_nonce_counter(uint8_t nonce[12], uint32_t hi, uint32_t lo);
/* 4 zero bytes + 8 ASCII bytes, e.g. "PV-Msg02". */
void bc_nonce_label(uint8_t nonce[12], const char label[8]);

/* One-shot helpers over contiguous buffers: out may equal in.
 * seal writes len bytes and then the 16-byte tag at out + len. */
void bc_aead_seal(const bc_kernels *k, const uint8_t key[32],
                  const uint8_t nonce[12], const uint8_t *aad, size_t aad_len,
                  const uint8_t *in, size_t len, uint8_t *out);
/* in holds len bytes of ciphertext followed by the tag. 0 on success. */
int bc_aead_open1(const bc_kernels *k, const uint8_t key[32],
                  const uint8_t nonce[12], const uint8_t *aad, size_t aad_len,
                  const uint8_t *in, size_t len, uint8_t *out);

#endif

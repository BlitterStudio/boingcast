/* bc_rng.h - random bytes for keys and nonces: ChaCha20 as a DRBG, seeded
 * with SHA-512 over the platform's entropy, rekeyed after every request
 * (fast key erasure). Good dice matter: every session key rolls them. */
#ifndef BC_RNG_H
#define BC_RNG_H

#include "bc_types.h"
#include "../crypto/bc_dispatch.h"

typedef struct bc_rng {
    const bc_kernels *k;
    uint8_t key[32];
    uint32_t counter;
} bc_rng;

void bc_rng_seed(bc_rng *r, const bc_kernels *k, const uint8_t *seed, size_t len);
/* Mix more entropy in (e.g. timer jitter between events). */
void bc_rng_mix(bc_rng *r, const uint8_t *data, size_t len);
void bc_rng_bytes(bc_rng *r, uint8_t *out, size_t len);

#endif

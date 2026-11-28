/* bc_rng.c - ChaCha20 DRBG with fast key erasure.
 * Every request burns the key it used: one ChaCha20 block, first half
 * becomes the next key, second half goes out. Steal the state later and
 * you still learn nothing about what came before. */
#include <string.h>
#include "bc_rng.h"
#include "../crypto/bc_hash.h"
#include "../crypto/bc_crypto_ref.h"

/* Key = first 32 bytes of SHA-512(seed), counter back to zero, scratch wiped. */
void bc_rng_seed(bc_rng *r, const bc_kernels *k, const uint8_t *seed, size_t len)
{
    uint8_t h[64];
    r->k = k;
    bc_sha512(seed, len, h);
    memcpy(r->key, h, 32);
    r->counter = 0;
    bc_wipe(h, sizeof h);
}

/* Fold extra entropy in: key = first 32 bytes of SHA-512(key || data). */
void bc_rng_mix(bc_rng *r, const uint8_t *data, size_t len)
{
    uint8_t h[64];
    bc_sha512_ctx c;
    bc_sha512_init(&c);
    bc_sha512_update(&c, r->key, 32);
    bc_sha512_update(&c, data, len);
    bc_sha512_final(&c, h);
    memcpy(r->key, h, 32);
    bc_wipe(h, sizeof h);
}

/* Hand out up to 32 bytes per ChaCha20 block, rekeying on every block,
 * through whatever chacha20 kernel the dispatcher picked for this CPU. */
void bc_rng_bytes(bc_rng *r, uint8_t *out, size_t len)
{
    static const uint8_t nonce[12] = { 'B', 'o', 'i', 'n', 'g', 'C', 'a', 's', 't', 'R', 'N', 'G' };
    uint32_t kw[8];
    uint8_t block[64];
    int i;
    while (len) {
        size_t n = len > 32 ? 32 : len;
        for (i = 0; i < 8; i++)
            kw[i] = bc_get_le32(r->key + 4 * i);
        r->k->chacha20_blocks(block, kw, nonce, r->counter++, 1);
        memcpy(r->key, block, 32);          /* new key first: old state gone for good */
        memcpy(out, block + 32, n);
        out += n;
        len -= n;
    }
    bc_wipe(block, sizeof block);
    bc_wipe(kw, sizeof kw);
}

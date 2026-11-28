/* bc_chacha20.c - ChaCha20 block function (RFC 8439), C reference kernel.
 *
 * Add, rotate, xor: 20 rounds of ARX that need no tables and no
 * multiplier, which makes ChaCha a friend of every CPU without a cache to
 * spare. This portable version is the yardstick for the asm kernels. */
#include "bc_crypto_ref.h"

#define ROTL(v, n) (((v) << (n)) | ((v) >> (32 - (n))))
#define QR(a, b, c, d) \
    a += b; d ^= a; d = ROTL(d, 16); \
    c += d; b ^= c; b = ROTL(b, 12); \
    a += b; d ^= a; d = ROTL(d, 8);  \
    c += d; b ^= c; b = ROTL(b, 7)

/* n consecutive 64-byte keystream blocks starting at counter. The state:
 * "expand 32-byte k", key, counter, 96-bit nonce; 10 double rounds
 * (column then diagonal), then the input is added back in. */
void bc_chacha20_blocks_c(uint8_t *out, const uint32_t key[8],
                          const uint8_t nonce[12], uint32_t counter, size_t n)
{
    uint32_t in[16], x[16];
    size_t b;
    int i;

    in[0] = 0x61707865UL; in[1] = 0x3320646eUL;
    in[2] = 0x79622d32UL; in[3] = 0x6b206574UL;
    for (i = 0; i < 8; i++)
        in[4 + i] = key[i];
    in[13] = bc_get_le32(nonce);
    in[14] = bc_get_le32(nonce + 4);
    in[15] = bc_get_le32(nonce + 8);

    for (b = 0; b < n; b++) {
        in[12] = counter + (uint32_t)b;
        for (i = 0; i < 16; i++)
            x[i] = in[i];
        for (i = 0; i < 10; i++) {
            QR(x[0], x[4], x[8], x[12]);
            QR(x[1], x[5], x[9], x[13]);
            QR(x[2], x[6], x[10], x[14]);
            QR(x[3], x[7], x[11], x[15]);
            QR(x[0], x[5], x[10], x[15]);
            QR(x[1], x[6], x[11], x[12]);
            QR(x[2], x[7], x[8], x[13]);
            QR(x[3], x[4], x[9], x[14]);
        }
        for (i = 0; i < 16; i++)
            bc_put_le32(out + 4 * i, x[i] + in[i]);
        out += 64;
    }
}

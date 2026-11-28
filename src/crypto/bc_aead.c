/* bc_aead.c - ChaCha20-Poly1305 AEAD (RFC 8439 section 2.8).
 *
 * The glue between the two primitives: ChaCha20 paints the keystream,
 * Poly1305 signs the result, and every audio packet runs through here on
 * its way out. Whichever kernels the dispatcher picked do the real work;
 * this file only makes sure they meet in the right order. */
#include <string.h>
#include "bc_aead.h"
#include "bc_crypto_ref.h"

/* Smaller packets are not worth the trip to a coprocessor: the bus round
 * trip would eat the win. */
#define BC_AEAD_HW_MIN 512

/* 4 zero bytes, then the 64-bit counter little-endian: lo first, hi second */
void bc_nonce_counter(uint8_t nonce[12], uint32_t hi, uint32_t lo)
{
    nonce[0] = nonce[1] = nonce[2] = nonce[3] = 0;
    bc_put_le32(nonce + 4, lo);
    bc_put_le32(nonce + 8, hi);
}

void bc_nonce_label(uint8_t nonce[12], const char label[8])
{
    nonce[0] = nonce[1] = nonce[2] = nonce[3] = 0;
    memcpy(nonce + 4, label, 8);
}

/* Constant-time compare: OR up all the differences, decide once at the
 * end. No early exit for a timing attacker to listen to. */
int bc_ct_compare(const uint8_t *a, const uint8_t *b, size_t n)
{
    uint8_t d = 0;
    while (n--)
        d |= (uint8_t)(*a++ ^ *b++);
    return d != 0;
}

/* A 68020 reads longs at any even address (and vbcc aligns to 2 only);
 * elsewhere longs need an address divisible by 4. */
#ifdef BC_AMIGA
#define BC_LONG_MASK 1
#else
#define BC_LONG_MASK 3
#endif

/* Scrub secrets through a volatile pointer so the compiler cannot decide
 * the stores are dead and skip them. */
void bc_wipe(void *p, size_t n)
{
    volatile uint8_t *v = (volatile uint8_t *)p;
    /* by longs where the buffer allows it: this runs for every packet */
    if ((((size_t)p) & BC_LONG_MASK) == 0) {
        volatile uint32_t *w = (volatile uint32_t *)p;
        for (; n >= 4; n -= 4) *w++ = 0;
        v = (volatile uint8_t *)w;
    }
    while (n--)
        *v++ = 0;
}

/* the 32-byte key as eight little-endian words, the way the kernels eat it */
static void key_words(uint32_t w[8], const uint8_t key[32])
{
    int i;
    for (i = 0; i < 8; i++)
        w[i] = bc_get_le32(key + 4 * i);
}

/* xor len bytes of keystream (blocks from counter 1; block 0 is the
 * Poly1305 key) into out. */
static void crypt(const bc_kernels *k, const uint32_t kw[8], const uint8_t nonce[12],
                  const uint8_t *in, uint8_t *out, size_t len)
{
    /* room for a whole audio packet (1412 bytes, 23 blocks): one call into
     * the kernel instead of one per 256 bytes; xor by longs when aligned */
    uint32_t ksw[384];
    uint8_t *ks = (uint8_t *)ksw;
    uint32_t ctr = 1;
    size_t i, chunk, used = 0;

    while (len) {
        chunk = len < sizeof ksw ? len : sizeof ksw;
        k->chacha20_blocks(ks, kw, nonce, ctr, (chunk + 63) >> 6);
        ctr += (uint32_t)((chunk + 63) >> 6);
        if (chunk > used) used = chunk;
        i = 0;
        if (((((size_t)in) | ((size_t)out)) & BC_LONG_MASK) == 0) {
            const uint32_t *iw = (const uint32_t *)(const void *)in;
            uint32_t *ow = (uint32_t *)(void *)out;
            size_t n = chunk >> 2, j;
            for (j = 0; j < n; j++)
                ow[j] = iw[j] ^ ksw[j];
            i = n << 2;
        }
        for (; i < chunk; i++)
            out[i] = (uint8_t)(in[i] ^ ks[i]);
        in += chunk;
        out += chunk;
        len -= chunk;
    }
    bc_wipe(ksw, (used + 63) & ~(size_t)63);
}

/* The RFC 8439 tag: one-time key from block 0, then aad, pad to 16,
 * ciphertext, pad to 16, and the two 64-bit little-endian lengths. */
static void mac(const bc_kernels *k, const uint32_t kw[8], const uint8_t nonce[12],
                const uint8_t *aad, size_t aad_len, const uint8_t *ct, size_t len,
                uint8_t tag[16])
{
    uint8_t otk[64], lens[16];
    bc_poly1305 p;

    k->chacha20_blocks(otk, kw, nonce, 0, 1);
    bc_poly1305_init(&p, k, otk);
    bc_poly1305_update(&p, aad, aad_len);
    bc_poly1305_pad16(&p);
    bc_poly1305_update(&p, ct, len);
    bc_poly1305_pad16(&p);
    bc_put_le32(lens, (uint32_t)aad_len); bc_put_le32(lens + 4, 0);
    bc_put_le32(lens + 8, (uint32_t)len); bc_put_le32(lens + 12, 0);
    bc_poly1305_update(&p, lens, 16);
    bc_poly1305_final(&p, tag);
    bc_wipe(otk, sizeof otk);
    bc_wipe(&p, sizeof p);
}

/* encrypt, then MAC the ciphertext; the tag lands right behind it */
void bc_aead_seal(const bc_kernels *k, const uint8_t key[32],
                  const uint8_t nonce[12], const uint8_t *aad, size_t aad_len,
                  const uint8_t *in, size_t len, uint8_t *out)
{
    uint32_t kw[8];
    key_words(kw, key);
    crypt(k, kw, nonce, in, out, len);
    mac(k, kw, nonce, aad, aad_len, out, len, out + len);
    bc_wipe(kw, sizeof kw);
}

/* verify first, decrypt only if the tag holds: forged bytes never get
 * turned into plaintext */
int bc_aead_open1(const bc_kernels *k, const uint8_t key[32],
                  const uint8_t nonce[12], const uint8_t *aad, size_t aad_len,
                  const uint8_t *in, size_t len, uint8_t *out)
{
    uint32_t kw[8];
    uint8_t tag[16];
    int bad;

    key_words(kw, key);
    mac(k, kw, nonce, aad, aad_len, in, len, tag);
    bad = bc_ct_compare(tag, in + len, 16);
    if (!bad)
        crypt(k, kw, nonce, in, out, len);
    bc_wipe(kw, sizeof kw);
    return bad ? -1 : 0;
}

/* Seal a batch in place. Big packets are offered to the coprocessor first
 * (aead_hw, if there is one); whatever it declines, or anything below
 * BC_AEAD_HW_MIN, goes through the CPU kernels. */
void bc_aead_seal_batch(const bc_kernels *k, const uint8_t key[32],
                        bc_aead_packet *p, size_t n)
{
    uint32_t kw[8];
    size_t i;

    key_words(kw, key);
    for (i = 0; i < n; i++) {
        if (k->aead_hw && p[i].len >= BC_AEAD_HW_MIN &&
            k->aead_hw->seal(k->aead_hw->ctx, key, p[i].nonce, p[i].aad, p[i].aad_len,
                             p[i].data, p[i].len, p[i].tag) == 0)
            continue;
        crypt(k, kw, p[i].nonce, p[i].data, p[i].data, p[i].len);
        mac(k, kw, p[i].nonce, p[i].aad, p[i].aad_len, p[i].data, p[i].len, p[i].tag);
    }
    bc_wipe(kw, sizeof kw);
}

/* the packet flavour of bc_aead_open1: tag check first, then decrypt */
int bc_aead_open(const bc_kernels *k, const uint8_t key[32], bc_aead_packet *p)
{
    uint32_t kw[8];
    uint8_t tag[16];
    int bad;

    key_words(kw, key);
    mac(k, kw, p->nonce, p->aad, p->aad_len, p->data, p->len, tag);
    bad = bc_ct_compare(tag, p->tag, 16);
    if (!bad)
        crypt(k, kw, p->nonce, p->data, p->data, p->len);
    bc_wipe(kw, sizeof kw);
    return bad ? -1 : 0;
}

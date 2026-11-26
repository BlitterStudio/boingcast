/* bc_aead.c - ChaCha20-Poly1305 AEAD (RFC 8439 section 2.8). */
#include <string.h>
#include "bc_aead.h"
#include "bc_crypto_ref.h"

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

int bc_ct_compare(const uint8_t *a, const uint8_t *b, size_t n)
{
    uint8_t d = 0;
    while (n--)
        d |= (uint8_t)(*a++ ^ *b++);
    return d != 0;
}

void bc_wipe(void *p, size_t n)
{
    volatile uint8_t *v = (volatile uint8_t *)p;
    while (n--)
        *v++ = 0;
}

static void key_words(uint32_t w[8], const uint8_t key[32])
{
    int i;
    for (i = 0; i < 8; i++)
        w[i] = bc_get_le32(key + 4 * i);
}

/* xor len bytes of keystream (blocks from counter 1) into out. */
static void crypt(const bc_kernels *k, const uint32_t kw[8], const uint8_t nonce[12],
                  const uint8_t *in, uint8_t *out, size_t len)
{
    uint8_t ks[256];
    uint32_t ctr = 1;
    size_t i, chunk;

    while (len) {
        chunk = len < sizeof ks ? len : sizeof ks;
        k->chacha20_blocks(ks, kw, nonce, ctr, (chunk + 63) >> 6);
        ctr += (uint32_t)((chunk + 63) >> 6);
        for (i = 0; i < chunk; i++)
            out[i] = (uint8_t)(in[i] ^ ks[i]);
        in += chunk;
        out += chunk;
        len -= chunk;
    }
    bc_wipe(ks, sizeof ks);
}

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

void bc_aead_seal_batch(const bc_kernels *k, const uint8_t key[32],
                        bc_aead_packet *p, size_t n)
{
    uint32_t kw[8];
    size_t i;

    key_words(kw, key);
    for (i = 0; i < n; i++) {
        crypt(k, kw, p[i].nonce, p[i].data, p[i].data, p[i].len);
        mac(k, kw, p[i].nonce, p[i].aad, p[i].aad_len, p[i].data, p[i].len, p[i].tag);
    }
    bc_wipe(kw, sizeof kw);
}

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

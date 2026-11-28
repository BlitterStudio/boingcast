/* bc_ppc_main.c - the PowerPC side of BoingCast for WarpOS (Phase 5
 * BlizzardPPC / CyberStorm PPC under AmigaOS 3): the Montgomery
 * exponentiation of the SRP pairing and the X25519 / Ed25519 operations
 * of pair-verify, with orlp's ed25519 code compiled for the PowerPC.
 * The 68k side (src/host/amiga/bc_ppc.c) calls the entry point at offset
 * 0 with RunPPC(), one job pointer in r3.
 *
 * Built with a PowerPC gcc into a raw block (tools/make_ppc_blob.sh) with
 * a table of absolute relocations that the 68k side applies after copying
 * it into memory; no library calls besides libgcc and the four below.
 *
 * The 68k plays conductor, the PowerPC plays the heavy solos: the modexp
 * and curve maths run here. */
#include <stddef.h>
#include <stdint.h>
#include "../../../third_party/ed25519/src/ed25519.h"
#include "../../../third_party/ed25519/src/x25519_raw.h"
#include "../bc_aead.h"
#include "../bc_crypto_ref.h"

#define MAXW 96

/* Shared with bc_ppc.c: every field 32 bits wide, big-endian on both CPUs.
 *   op 1 table:  a0 table, a1 base_m, a2 one_m, a3 m, a4 m0inv, a5 nw
 *   op 2 run:    a0 acc, a1 table, a2 e, a3 n, a4 m, a5 m0inv, a6 nw
 *   op 3 check:  returns "Boin"
 *   op 4 x25519: a0 out, a1 scalar, a2 point (0: the base point)
 *   op 5 ed25519 public: a0 pub, a1 seed
 *   op 6 ed25519 sign:   a0 sig, a1 seed, a2 m, a3 len
 *   op 7 ed25519 verify: a0 sig, a1 pub, a2 m, a3 len; 1 good, 2 bad
 *   op 8 ChaCha20-Poly1305 seal in place: a0 key, a1 nonce, a2 aad,
 *        a3 aad_len, a4 data, a5 len, a6 tag
 * Every op returns 0 when it did not run. */
struct bc_ppc_job {
    uint32_t op;
    uint32_t a[7];
};

#define P(i) ((void *)(uintptr_t)j->a[i])

/* What the compiler may call on its own (struct copies, clearing): the
 * four libc routines, byte loops, nothing fancy. */
void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *dd = d;
    const unsigned char *ss = s;
    while (n--) *dd++ = *ss++;
    return d;
}
void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *dd = d;
    const unsigned char *ss = s;
    if (dd < ss) { while (n--) *dd++ = *ss++; }
    else { dd += n; ss += n; while (n--) *--dd = *--ss; }
    return d;
}
void *memset(void *d, int c, size_t n)
{
    unsigned char *dd = d;
    while (n--) *dd++ = (unsigned char)c;
    return d;
}
int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;
    for (; n; n--, x++, y++)
        if (*x != *y) return *x - *y;
    return 0;
}

/* bc_mont_mul_c again, for the PowerPC: CIOS word by word, then one
 * conditional subtract (here without bc_bignum, so it stands alone). */
static void mont_mul(uint32_t *out, const uint32_t *a, const uint32_t *b,
                     const uint32_t *m, uint32_t m0inv, uint32_t nw)
{
    uint32_t t[MAXW + 2];
    uint32_t i, j;

    for (i = 0; i < nw + 2; i++)
        t[i] = 0;
    for (i = 0; i < nw; i++) {
        uint64_t c = 0, s;
        uint32_t q, bi = b[i];
        for (j = 0; j < nw; j++) {
            s = (uint64_t)t[j] + (uint64_t)a[j] * bi + c;
            t[j] = (uint32_t)s;
            c = s >> 32;
        }
        s = (uint64_t)t[nw] + c;
        t[nw] = (uint32_t)s;
        t[nw + 1] = (uint32_t)(s >> 32);

        q = t[0] * m0inv;
        s = (uint64_t)t[0] + (uint64_t)q * m[0];
        c = s >> 32;
        for (j = 1; j < nw; j++) {
            s = (uint64_t)t[j] + (uint64_t)q * m[j] + c;
            t[j - 1] = (uint32_t)s;
            c = s >> 32;
        }
        s = (uint64_t)t[nw] + c;
        t[nw - 1] = (uint32_t)s;
        t[nw] = t[nw + 1] + (uint32_t)(s >> 32);
    }
    /* t < 2m: subtract m once if t >= m */
    {
        int ge = t[nw] != 0;
        if (!ge) {
            ge = 1;
            for (i = nw; i-- > 0;) {
                if (t[i] != m[i]) {
                    ge = t[i] > m[i];
                    break;
                }
            }
        }
        if (ge) {
            uint32_t br = 0;
            for (i = 0; i < nw; i++) {
                uint64_t d = (uint64_t)t[i] - m[i] - br;
                t[i] = (uint32_t)d;
                br = (uint32_t)(d >> 32) & 1;
            }
        }
    }
    for (i = 0; i < nw; i++)
        out[i] = t[i];
}

static void copy(uint32_t *d, const uint32_t *s, uint32_t n)
{
    while (n--)
        *d++ = *s++;
}

/* scrub secrets through volatile, so the stores cannot be optimised away */
static void wipe(void *p, size_t n)
{
    volatile unsigned char *v = p;
    while (n--) *v++ = 0;
}

/* the plain C kernels for op 8: ChaCha20 and Poly1305 only, no hardware */
static const bc_kernels ckern = { bc_chacha20_blocks_c, bc_poly1305_blocks_c, 0, 0, { 0 }, 0, 0 };

/* The entry point, placed at offset 0 by its section: one job in, one
 * answer out. Dispatch on op, see the table at struct bc_ppc_job. */
__attribute__((section(".text.entry")))
uint32_t bc_ppc_entry(struct bc_ppc_job *j)
{
    uint32_t i, s;

    switch (j->op) {
    case 1: {
        uint32_t *table = P(0);
        const uint32_t *base_m = P(1), *one_m = P(2), *m = P(3);
        uint32_t m0inv = j->a[4], nw = j->a[5];
        if (nw == 0 || nw > MAXW) return 0;
        copy(table, one_m, nw);
        copy(table + nw, base_m, nw);
        for (i = 2; i < 16; i++)
            mont_mul(table + i * nw, table + (i - 1) * nw, base_m, m, m0inv, nw);
        return 1;
    }
    case 2: {
        uint32_t *acc = P(0);
        const uint32_t *table = P(1), *m = P(4);
        const uint8_t *e = P(2);
        uint32_t n = j->a[3], m0inv = j->a[5], nw = j->a[6];
        if (nw == 0 || nw > MAXW) return 0;
        for (i = 0; i < n; i++) {
            uint32_t half;
            for (half = 0; half < 2; half++) {
                uint32_t nib = half ? (e[i] & 15u) : (e[i] >> 4);
                for (s = 0; s < 4; s++)
                    mont_mul(acc, acc, acc, m, m0inv, nw);
                mont_mul(acc, acc, table + nib * nw, m, m0inv, nw);
            }
        }
        return 1;
    }
    case 3:
        return 0x426f696eUL;      /* "Boin": are you there? (the "g" is implied) */
    case 4:
        if (j->a[2])
            x25519_scalarmult(P(0), P(1), P(2));
        else
            x25519_base(P(0), P(1));
        return 1;
    case 5: {
        unsigned char priv[64];
        ed25519_create_keypair(P(0), priv, P(1));
        wipe(priv, sizeof priv);
        return 1;
    }
    case 6: {
        unsigned char pub[32], priv[64];
        ed25519_create_keypair(pub, priv, P(1));
        ed25519_sign(P(0), P(2), j->a[3], pub, priv);
        wipe(priv, sizeof priv);
        return 1;
    }
    case 7:
        return ed25519_verify(P(0), P(2), j->a[3], P(1)) ? 1 : 2;
    case 8: {
        bc_aead_packet p;
        const uint8_t *nonce = P(1);
        for (i = 0; i < 12; i++)
            p.nonce[i] = nonce[i];
        p.aad = P(2);
        p.aad_len = j->a[3];
        p.data = P(4);
        p.len = j->a[5];
        p.tag = P(6);
        bc_aead_seal_batch(&ckern, P(0), &p, 1);
        return 1;
    }
    }
    return 0;
}

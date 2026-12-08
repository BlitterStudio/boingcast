/* bc_zzcrypto.h - a ZZ9000's crypto service as a coprocessor for the
 * pairing and the stream: X25519, whole SRP exponentiations and, when it
 * wins the race, ChaCha20-Poly1305. The card has no Ed25519 and no
 * SHA-512, so those stay on the 68k.
 *
 * Portable: the host hands in the card's operations (src/host/amiga/
 * bc_zz9k.c over zz9k.library; the PC tests a stand-in). Before anything
 * is hooked in, each operation must give a known answer (bc_zz_kat.h; the
 * stream's seal the same bytes as the 68k). A call that fails later
 * (anything but "busy") switches that operation off for the rest of the
 * run, so a card that stops answering cannot hold up a pairing twice. */
#ifndef BC_ZZCRYPTO_H
#define BC_ZZCRYPTO_H

#include "bc_dispatch.h"
#include "bc_hash.h"

/* zz9k.library status codes the hooks tell apart */
#define BC_ZZS_OK          0
#define BC_ZZS_BUSY        2
#define BC_ZZS_UNSUPPORTED 3
#define BC_ZZS_BAD_REQUEST 4
#define BC_ZZS_TIMEOUT     7
/* not a card status: the host declines this one call (too big for its
 * buffer, another task); the 68k does it, the card stays in */
#define BC_ZZS_DECLINE     0x7FFF

/* The card's operations; each returns a zz9k status. NULL: not offered.
 * seal leaves data and tag untouched unless it returns OK. */
typedef struct bc_zz_ops {
    void *ctx;
    int (*x25519)(void *ctx, uint8_t out[32], const uint8_t scalar[32], const uint8_t point[32]);
    int (*modpow)(void *ctx, uint8_t *out, const uint8_t *base, const uint8_t *ex, size_t ex_len,
                  const uint8_t *modulus, size_t mod_len);
    int (*seal)(void *ctx, const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad,
                size_t aad_len, uint8_t *data, size_t len, uint8_t tag[16]);
    void (*pause)(void *ctx);       /* a short wait before a busy card is asked again; may be NULL */
} bc_zz_ops;

#define BC_ZZ_USE_X25519 1
#define BC_ZZ_USE_POWMOD 2
#define BC_ZZ_USE_AEAD   4

typedef struct bc_zz {
    bc_zz_ops ops;
    bc_curve_hw curve;
    bc_powmod_hw pow;
    bc_aead_hw aead;
    bc_bool kx_on, base_on, pow_on, aead_on;
    bc_bool pow_later;              /* busy at start: the SRP exam sits at the first pairing */
    bc_bool curve_set;              /* the curve hook is ours */
    unsigned long busy, faults;     /* calls handed back to the 68k */
    char note[160];                 /* what the start found, for the log */
} bc_zz;

/* Sit the exams and hook in what passed, only where no other coprocessor
 * (a PowerPC) already sits. now_us may be NULL: then no race, no AEAD.
 * Returns the BC_ZZ_USE_* mask. */
int bc_zz_attach(bc_zz *z, bc_kernels *k, const bc_zz_ops *ops,
                 uint64_t (*now_us)(void *), void *clk_ctx);
/* What runs on the card right now (BC_ZZ_USE_*): less than at attach once
 * an operation was switched off. */
int bc_zz_use(const bc_zz *z);
/* Unhook what is ours. */
void bc_zz_detach(bc_zz *z, bc_kernels *k);

#endif

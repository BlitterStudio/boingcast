/* bc_srp.h - SRP-6a client for HomeKit pair-setup (3072-bit group, g = 5,
 * SHA-512, user "Pair-Setup"), as airplay2-sender-cpp and pair_ap do it.
 * The struct is large (about 8 KB of workspace): allocate it from the heap,
 * not on an Amiga task stack. A 4 KB default stack would not survive the
 * encounter. */
#ifndef BC_SRP_H
#define BC_SRP_H

#include "bc_bignum.h"

typedef struct bc_srp {
    const bc_kernels *k;
    uint32_t a[8];                 /* secret exponent, 256 bits */
    uint8_t a_be[32];
    uint8_t A[384];                /* public A, natural length */
    size_t A_len;
    uint8_t K[64];                 /* session key = SHA512(S) */
    uint8_t M1[64];
    bc_bool started, processed;
    bc_bn_progress progress;       /* optional, for the pairing requester */
    void *pctx;
    uint32_t table[16 * BC_BN_MAXW];
    uint32_t t1[BC_BN_MAXW], t2[BC_BN_MAXW], t3[BC_BN_MAXW];
} bc_srp;

/* Compute A = g^a from 32 secret bytes. The long part; may run ahead of
 * time while the commodity is idle. */
void bc_srp_start(bc_srp *s, const bc_kernels *k, const uint8_t secret[32]);

/* With the receiver's salt and B: K and M1. Returns 0, or -1 if B is
 * unusable (zero mod N, or too long). */
int bc_srp_process(bc_srp *s, const char *password, const uint8_t *salt,
                   size_t salt_len, const uint8_t *B, size_t B_len);

/* 0 if the receiver's proof M2 = H(A | M1 | K) matches. */
int bc_srp_verify(const bc_srp *s, const uint8_t M2[64]);

/* Overwrite all secrets. */
void bc_srp_clear(bc_srp *s);

#endif

/* bc_rsa.h - the public half of RSA, for TLS's RSA key exchange.
 *
 * Some Cast receiver programs (AirReceiver on Windows, for one) offer no
 * ECDHE suite at all, only TLS_RSA_WITH_AES_*_GCM: the client encrypts the
 * premaster secret to the RSA key in the server's certificate. That needs
 * only the public operation (a small exponent, usually 65537) and the
 * certificate's SubjectPublicKeyInfo, both here. Nothing is signed or
 * verified with it. */
#ifndef BC_RSA_H
#define BC_RSA_H

#include "../core/bc_types.h"
#include "bc_dispatch.h"
#include "bc_bignum.h"

#define BC_RSA_MAX (4 * BC_BN_MAXW)     /* bytes of modulus: up to 3072 bits, the bignum limit */
#define BC_RSA_MIN 128                  /* at least 1024 bits */

typedef struct bc_rsa_pub {
    uint8_t n[BC_RSA_MAX];              /* modulus, big-endian, no leading zero */
    size_t nlen;
    uint32_t e;                         /* public exponent (odd, >= 3) */
} bc_rsa_pub;

/* The RSA key of an X.509 certificate (DER). 0, or -1 when the certificate
 * holds no RSA key of a size we take. */
int bc_rsa_from_cert(bc_rsa_pub *k, const uint8_t *cert, size_t len);

/* PKCS#1 v1.5 encryption (block type 2, RFC 8017 7.2.1): out gets nlen
 * bytes. seed (32 bytes, secret) is expanded into the non-zero padding.
 * 0, or -1 when msg does not fit. */
int bc_rsa_encrypt(const bc_kernels *kern, const bc_rsa_pub *k, uint8_t *out,
                   const uint8_t *msg, size_t len, const uint8_t seed[32]);

/* out = base^e mod n, all nlen bytes big-endian (base < n); the core of
 * bc_rsa_encrypt, open for the tests. */
void bc_rsa_public(const bc_kernels *kern, const bc_rsa_pub *k, uint8_t *out, const uint8_t *base);

#endif

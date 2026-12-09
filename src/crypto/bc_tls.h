/* bc_tls.h - a small TLS 1.2 client, sans-I/O, for the Google Cast channel.
 *
 * Three cipher suites, in this order:
 * TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256 (RFC 7905), which Google's
 * own receivers offer and BoingCast has the fast primitives for,
 * TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256 (RFC 5289) for receivers that do
 * not know the first, such as programs built on Windows' own TLS, and
 * TLS_RSA_WITH_AES_128_GCM_SHA256 (RFC 5288) for receiver programs that
 * offer no ECDHE at all (AirReceiver): the premaster secret goes under the
 * certificate's RSA key, without forward secrecy, so it is offered last. The
 * server certificate is not checked: Cast devices
 * present self-signed certificates and every sender accepts them (the
 * device authentication of the Cast protocol is optional and skipped).
 * The handshake transcript and the server's Finished are verified.
 *
 * Sans-I/O: bytes go in through bc_tls_feed, bytes come out through the
 * send callback, and the socket stays somebody else's problem. */
#ifndef BC_TLS_H
#define BC_TLS_H

#include "../core/bc_types.h"
#include "bc_dispatch.h"
#include "bc_sha256.h"
#include "bc_aesgcm.h"
#include "bc_rsa.h"

#define BC_TLS_RX   (16384 + 512)       /* one record with its overhead */
#define BC_TLS_HS   16384               /* handshake messages (the certificates) */

typedef struct bc_tls_cb {
    void *ctx;
    void (*send)(void *ctx, const uint8_t *d, size_t n);       /* bytes for the socket */
    void (*data)(void *ctx, const uint8_t *d, size_t n);       /* decrypted application data */
} bc_tls_cb;

typedef struct bc_tls {
    const bc_kernels *k;
    bc_tls_cb cb;
    int state;
    uint8_t crandom[32], srandom[32], priv[32], spub[32], master[48];
    uint8_t ckey[32], skey[32], civ[12], siv[12];
    uint32_t cseq, sseq;                /* record sequence numbers (low 32 bits suffice) */
    unsigned suite;                     /* the one the receiver picked */
    bc_aesgcm cgcm, sgcm;               /* the AES suites' keys (their IVs: four bytes of civ, siv) */
    bc_rsa_pub rsa;                     /* the certificate's key, for the RSA suite */
    bc_bool rx_secure;
    bc_sha256_ctx hs;                   /* the handshake transcript */
    uint8_t hsbuf[BC_TLS_HS];
    size_t hslen;
    uint8_t rx[BC_TLS_RX];
    size_t rxlen;
    uint8_t tx[4096 + 64];
    const char *err;
} bc_tls;

/* Reset and send the ClientHello. random: 64 bytes (client random, key). */
void bc_tls_start(bc_tls *t, const bc_kernels *k, const bc_tls_cb *cb, const uint8_t random[64]);
/* Bytes from the socket. Returns 0, or -1 with t->err set (then close). */
int bc_tls_feed(bc_tls *t, const uint8_t *d, size_t n);
/* Encrypt and send application data (only once bc_tls_ready). */
void bc_tls_write(bc_tls *t, const uint8_t *d, size_t n);
bc_bool bc_tls_ready(const bc_tls *t);
/* A close_notify alert (polite close). */
void bc_tls_close(bc_tls *t);

#endif

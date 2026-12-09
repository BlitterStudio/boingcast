/* bc_tls.c - TLS 1.2 client: ECDHE (X25519) + RSA with ChaCha20-Poly1305
 * or AES-128-GCM, or RSA key exchange with AES-128-GCM. RFC 5246 (TLS 1.2),
 * RFC 7905 (ChaCha20-Poly1305 suites), RFC 5288/5289 (AES-GCM suites),
 * RFC 8422 (ECDHE), RFC 8017 (PKCS#1). See bc_tls.h for what is and is not
 * checked.
 *
 * A TLS stack that fits in one screenful of state machine: three suites, one
 * curve, no session resumption, no renegotiation. The crypto it needs was
 * already here for AirPlay, so the Cast channel gets it nearly for free. */
#include <string.h>
#include "bc_tls.h"
#include "bc_aead.h"
#include "bc_hash.h"
#include "bc_crypto_ref.h"

/* handshake states, in the order the conversation walks through them */
enum { T_IDLE, T_HELLO, T_KEYS, T_WAIT_CCS, T_WAIT_FIN, T_READY, T_FAILED };

#define REC_CCS   20
#define REC_ALERT 21
#define REC_HS    22
#define REC_APP   23

#define HS_SERVER_HELLO 2
#define HS_CERT         11
#define HS_SKE          12
#define HS_CERT_REQ     13
#define HS_DONE         14
#define HS_CKE          16
#define HS_FINISHED     20

#define SUITE_CHACHA 0xCCA8U            /* ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256 */
#define SUITE_AESGCM 0xC02FU            /* ECDHE_RSA_WITH_AES_128_GCM_SHA256 */
#define SUITE_RSAGCM 0x009CU            /* RSA_WITH_AES_128_GCM_SHA256: no ECDHE */

/* both AES-GCM suites share the record layer and the key block */
#define GCM(t) ((t)->suite == SUITE_AESGCM || (t)->suite == SUITE_RSAGCM)

/* game over: remember why, refuse everything from now on */
static int fail(bc_tls *t, const char *why)
{
    t->err = why;
    t->state = T_FAILED;
    return -1;
}

/* a plaintext record: type, version 3.3, length, payload */
static void record(bc_tls *t, int type, const uint8_t *d, size_t n)
{
    uint8_t *r = t->tx;
    r[0] = (uint8_t)type;
    r[1] = 3; r[2] = 3;
    r[3] = (uint8_t)(n >> 8); r[4] = (uint8_t)n;
    memcpy(r + 5, d, n);
    t->cb.send(t->cb.ctx, r, n + 5);
}

/* nonce = IV xor the 64-bit sequence number (RFC 7905 2); the high 32 bits
 * of the sequence are zero here, so only the last four bytes change */
static void nonce(uint8_t out[12], const uint8_t iv[12], uint32_t seq)
{
    memcpy(out, iv, 12);
    out[8] ^= (uint8_t)(seq >> 24); out[9] ^= (uint8_t)(seq >> 16);
    out[10] ^= (uint8_t)(seq >> 8); out[11] ^= (uint8_t)seq;
}

/* the 13-byte AEAD additional data: seq_num(8) | type | version | length */
static void aad(uint8_t a[13], uint32_t seq, int type, size_t len)
{
    memset(a, 0, 4);
    a[4] = (uint8_t)(seq >> 24); a[5] = (uint8_t)(seq >> 16); a[6] = (uint8_t)(seq >> 8); a[7] = (uint8_t)seq;
    a[8] = (uint8_t)type; a[9] = 3; a[10] = 3;
    a[11] = (uint8_t)(len >> 8); a[12] = (uint8_t)len;
}

/* the AES-GCM nonce: four bytes from the key block, then eight that travel
 * in front of each record (RFC 5288 3); ours are the sequence number */
static void gcm_nonce(uint8_t out[12], const uint8_t iv[12], const uint8_t explicit8[8])
{
    memcpy(out, iv, 4);
    memcpy(out + 4, explicit8, 8);
}

/* an encrypted record: header, ciphertext, 16-byte tag (AES-GCM: its
 * eight nonce bytes first); bumps cseq */
static void sealed(bc_tls *t, int type, const uint8_t *d, size_t n)
{
    uint8_t nc[12], ad[13], *r = t->tx;
    size_t extra = GCM(t) ? 8 : 0;
    aad(ad, t->cseq, type, n);
    r[0] = (uint8_t)type;
    r[1] = 3; r[2] = 3;
    r[3] = (uint8_t)((n + extra + 16) >> 8); r[4] = (uint8_t)(n + extra + 16);
    if (extra) {
        memcpy(r + 5, ad, 8);               /* the sequence number, 64 bits */
        gcm_nonce(nc, t->civ, r + 5);
        bc_aesgcm_seal(&t->cgcm, nc, ad, 13, d, n, r + 13);
    } else {
        nonce(nc, t->civ, t->cseq);
        bc_aead_seal(t->k, t->ckey, nc, ad, 13, d, n, r + 5);
    }
    t->cseq++;
    t->cb.send(t->cb.ctx, r, n + extra + 21);
}

/* wrap a handshake body in its 4-byte header, add it to the transcript,
 * send it plain or sealed */
static void hs_send(bc_tls *t, int type, const uint8_t *body, size_t n, bc_bool secure)
{
    uint8_t m[4 + 2 + BC_RSA_MAX];
    m[0] = (uint8_t)type;
    m[1] = 0; m[2] = (uint8_t)(n >> 8); m[3] = (uint8_t)n;
    memcpy(m + 4, body, n);
    bc_sha256_update(&t->hs, m, n + 4);
    if (secure) sealed(t, REC_HS, m, n + 4);
    else record(t, REC_HS, m, n + 4);
}

/* The opening move: a ClientHello offering the three suites (ChaCha20 first:
 * the one we are quick at; RSA key exchange last) and x25519, with no session id and no
 * compression. */
void bc_tls_start(bc_tls *t, const bc_kernels *k, const bc_tls_cb *cb, const uint8_t random[64])
{
    static const uint8_t ext[] = {
        0x00, 0x0a, 0x00, 0x04, 0x00, 0x02, 0x00, 0x1d,                 /* supported_groups: x25519 */
        0x00, 0x0b, 0x00, 0x02, 0x01, 0x00,                             /* ec_point_formats: uncompressed */
        0x00, 0x0d, 0x00, 0x0e, 0x00, 0x0c,                             /* signature_algorithms */
        0x08, 0x04, 0x04, 0x01, 0x08, 0x05, 0x05, 0x01, 0x08, 0x06, 0x06, 0x01,
        0xff, 0x01, 0x00, 0x01, 0x00                                    /* renegotiation_info, empty */
    };
    uint8_t h[128];
    size_t n = 0;
    memset(t, 0, sizeof *t);
    t->k = k;
    t->cb = *cb;
    memcpy(t->crandom, random, 32);
    memcpy(t->priv, random + 32, 32);
    bc_sha256_init(&t->hs);
    h[n++] = 3; h[n++] = 3;
    memcpy(h + n, t->crandom, 32); n += 32;
    h[n++] = 0;                                         /* no session id */
    h[n++] = 0; h[n++] = 6;
    h[n++] = (uint8_t)(SUITE_CHACHA >> 8); h[n++] = (uint8_t)SUITE_CHACHA;
    h[n++] = (uint8_t)(SUITE_AESGCM >> 8); h[n++] = (uint8_t)SUITE_AESGCM;
    h[n++] = (uint8_t)(SUITE_RSAGCM >> 8); h[n++] = (uint8_t)SUITE_RSAGCM;    /* last: no forward secrecy */
    h[n++] = 1; h[n++] = 0;                             /* no compression */
    h[n++] = 0; h[n++] = (uint8_t)sizeof ext;
    memcpy(h + n, ext, sizeof ext); n += sizeof ext;
    hs_send(t, 1, h, n, BC_FALSE);
    t->state = T_HELLO;
}

bc_bool bc_tls_ready(const bc_tls *t) { return t->state == T_READY; }

/* premaster (the ECDHE shared secret, or the RSA-sent one) -> master secret (48 bytes) -> key block: client
 * key, server key, client IV, server IV (32 + 32 + 12 + 12 = 88 bytes; for
 * AES-128-GCM 16 + 16 + 4 + 4 = 40) */
static void derive(bc_tls *t, const uint8_t *pre, size_t plen)
{
    uint8_t seed[64], kb[88];
    memcpy(seed, t->crandom, 32);
    memcpy(seed + 32, t->srandom, 32);
    bc_tls_prf(pre, plen, "master secret", seed, 64, t->master, 48);
    memcpy(seed, t->srandom, 32);
    memcpy(seed + 32, t->crandom, 32);
    bc_tls_prf(t->master, 48, "key expansion", seed, 64, kb, sizeof kb);
    if (GCM(t)) {
        bc_aesgcm_init(&t->cgcm, kb);
        bc_aesgcm_init(&t->sgcm, kb + 16);
        memcpy(t->civ, kb + 32, 4);
        memcpy(t->siv, kb + 36, 4);
    } else {
        memcpy(t->ckey, kb, 32);
        memcpy(t->skey, kb + 32, 32);
        memcpy(t->civ, kb + 64, 12);
        memcpy(t->siv, kb + 76, 12);
    }
    bc_wipe(kb, sizeof kb);
}

/* verify_data: PRF over the transcript hash so far (copied, so the
 * running transcript keeps going) */
static void finished(bc_tls *t, const char *label, uint8_t out[12])
{
    bc_sha256_ctx c = t->hs;
    uint8_t h[32];
    bc_sha256_final(&c, h);
    bc_tls_prf(t->master, 48, label, h, 32, out, 12);
}

/* After ServerHelloDone: ClientKeyExchange, ChangeCipherSpec, Finished. */
static int client_flight(bc_tls *t)
{
    uint8_t cke[2 + BC_RSA_MAX], fin[12];
    static const uint8_t ccs = 1;
    size_t cl;
    if (t->suite == SUITE_RSAGCM) {
        /* premaster: version 3.3 and 46 secret bytes, sent under the
         * certificate's RSA key; both it and the padding seed come from
         * priv (unused by this suite) through the PRF */
        uint8_t pre[48], seed[32];
        if (!t->rsa.nlen) return fail(t, "TLS: the receiver's certificate holds no usable RSA key");
        pre[0] = 3; pre[1] = 3;
        bc_tls_prf(t->priv, 32, "boingcast premaster", t->crandom, 32, pre + 2, 46);
        bc_tls_prf(t->priv, 32, "boingcast padding", t->crandom, 32, seed, 32);
        cke[0] = (uint8_t)(t->rsa.nlen >> 8); cke[1] = (uint8_t)t->rsa.nlen;
        if (bc_rsa_encrypt(t->k, &t->rsa, cke + 2, pre, 48, seed))
            return fail(t, "TLS: the receiver's certificate holds no usable RSA key");
        cl = 2 + t->rsa.nlen;
        derive(t, pre, 48);
        bc_wipe(pre, sizeof pre);
        bc_wipe(seed, sizeof seed);
    } else {
        uint8_t shared[32];
        int bad = bc_x25519_shared(shared, t->priv, t->spub);  /* low-order point: an all-zero secret */
        if (!bad) derive(t, shared, 32);
        bc_wipe(shared, sizeof shared);
        if (bad) return fail(t, "TLS: the receiver's key share is not usable");
        cke[0] = 32;
        bc_x25519_public(cke + 1, t->priv);
        cl = 33;
    }
    hs_send(t, HS_CKE, cke, cl, BC_FALSE);
    record(t, REC_CCS, &ccs, 1);
    finished(t, "client finished", fin);
    hs_send(t, HS_FINISHED, fin, 12, BC_TRUE);
    memset(t->priv, 0, sizeof t->priv);
    t->state = T_WAIT_CCS;
    return 0;
}

/* one complete handshake message; m points at its 4-byte header. Every
 * message goes into the transcript; the server's Finished is checked
 * against the transcript before itself. */
static int handshake(bc_tls *t, const uint8_t *m, size_t n)
{
    int type = m[0];
    const uint8_t *b = m + 4;
    size_t bl = n - 4;
    if (type == HS_FINISHED) {
        uint8_t want[12];
        if (t->state != T_WAIT_FIN || bl != 12) return fail(t, "TLS: unexpected Finished");
        finished(t, "server finished", want);
        if (memcmp(want, b, 12)) return fail(t, "TLS: the server's Finished does not verify");
        bc_sha256_update(&t->hs, m, n);
        t->state = T_READY;
        return 0;
    }
    bc_sha256_update(&t->hs, m, n);
    switch (type) {
    case HS_SERVER_HELLO: {
        size_t sid;
        if (t->state != T_HELLO || bl < 38) return fail(t, "TLS: unexpected ServerHello");
        if (b[0] != 3 || b[1] != 3) return fail(t, "TLS: the receiver does not speak TLS 1.2");
        memcpy(t->srandom, b + 2, 32);
        sid = b[34];
        if (bl < 35 + sid + 3) return fail(t, "TLS: short ServerHello");
        t->suite = (unsigned)b[35 + sid] << 8 | b[36 + sid];
        if (t->suite != SUITE_CHACHA && t->suite != SUITE_AESGCM && t->suite != SUITE_RSAGCM)
            return fail(t, "TLS: the receiver chose another cipher");
        t->state = T_KEYS;
        return 0;
    }
    case HS_CERT:
        if (t->state != T_KEYS) return fail(t, "TLS: unexpected Certificate");
        /* certificate_list<3>, the first one the server's own (<3> each);
         * only the RSA suite needs its key, the others ignore it */
        if (t->suite == SUITE_RSAGCM) {
            size_t cl;
            if (bl < 6) return fail(t, "TLS: short Certificate");
            cl = (size_t)b[3] << 16 | (size_t)b[4] << 8 | b[5];
            if (cl > bl - 6 || bc_rsa_from_cert(&t->rsa, b + 6, cl))
                return fail(t, "TLS: the receiver's certificate holds no usable RSA key");
        }
        return 0;
    case HS_SKE:
        /* ECParameters: named_curve (3), x25519 (0x001d), 32-byte point */
        if (t->state != T_KEYS || t->suite == SUITE_RSAGCM || bl < 36 || b[0] != 3 || b[1] != 0 || b[2] != 0x1d || b[3] != 32)
            return fail(t, "TLS: the receiver chose another key exchange");
        memcpy(t->spub, b + 4, 32);
        return 0;
    case HS_CERT_REQ:
        return fail(t, "TLS: the receiver asks for a client certificate");
    case HS_DONE:
        if (t->state != T_KEYS) return fail(t, "TLS: unexpected ServerHelloDone");
        return client_flight(t);
    default:
        return 0;                       /* NewSessionTicket and others: not asked for */
    }
}

/* handshake bytes from one record: may hold several messages or a part,
 * so they are gathered in hsbuf and cut into whole messages */
static int hs_bytes(bc_tls *t, const uint8_t *d, size_t n)
{
    if (t->hslen + n > sizeof t->hsbuf) return fail(t, "TLS: handshake too large");
    memcpy(t->hsbuf + t->hslen, d, n);
    t->hslen += n;
    for (;;) {
        size_t ml;
        if (t->hslen < 4) return 0;
        ml = 4 + ((size_t)t->hsbuf[1] << 16 | (size_t)t->hsbuf[2] << 8 | t->hsbuf[3]);
        if (ml > sizeof t->hsbuf) return fail(t, "TLS: handshake message too large");
        if (t->hslen < ml) return 0;
        if (handshake(t, t->hsbuf, ml)) return -1;
        memmove(t->hsbuf, t->hsbuf + ml, t->hslen - ml);
        t->hslen -= ml;
    }
}

/* One whole record: decrypted in place once the server's CCS has been
 * seen, then dispatched by type. */
static int one_record(bc_tls *t, int type, uint8_t *body, size_t n)
{
    if (t->rx_secure) {
        uint8_t nc[12], ad[13];
        if (GCM(t)) {
            if (n < 24) return fail(t, "TLS: short record");
            n -= 24;
            gcm_nonce(nc, t->siv, body);
            aad(ad, t->sseq, type, n);
            if (bc_aesgcm_open(&t->sgcm, nc, ad, 13, body + 8, n, body + 8))
                return fail(t, "TLS: a record did not verify");
            body += 8;
        } else {
            if (n < 16) return fail(t, "TLS: short record");
            n -= 16;
            nonce(nc, t->siv, t->sseq);
            aad(ad, t->sseq, type, n);
            if (bc_aead_open1(t->k, t->skey, nc, ad, 13, body, n, body))
                return fail(t, "TLS: a record did not verify");
        }
        t->sseq++;
    }
    switch (type) {
    case REC_HS:
        return hs_bytes(t, body, n);
    case REC_CCS:
        if (t->state != T_WAIT_CCS || n != 1) return fail(t, "TLS: unexpected ChangeCipherSpec");
        t->rx_secure = BC_TRUE;
        t->state = T_WAIT_FIN;
        return 0;
    case REC_ALERT:
        if (n >= 2 && body[1] == 0) return fail(t, "TLS: closed by the receiver");
        return fail(t, n >= 2 && body[1] == 40 ? "TLS: handshake refused by the receiver" :
                       "TLS: alert from the receiver");
    case REC_APP:
        if (t->state != T_READY) return fail(t, "TLS: data before the handshake ended");
        if (n) t->cb.data(t->cb.ctx, body, n);
        return 0;
    default:
        return fail(t, "TLS: unknown record");
    }
}

/* Socket bytes in, any slicing: gather the 5-byte header, then the body,
 * hand each complete record on. */
int bc_tls_feed(bc_tls *t, const uint8_t *d, size_t n)
{
    if (t->state == T_FAILED) return -1;
    while (n) {
        size_t take, rl;
        /* gather one record in rx */
        if (t->rxlen < 5) {
            take = 5 - t->rxlen;
            if (take > n) take = n;
            memcpy(t->rx + t->rxlen, d, take);
            t->rxlen += take; d += take; n -= take;
            if (t->rxlen < 5) return 0;
        }
        rl = (size_t)t->rx[3] << 8 | t->rx[4];
        if (rl + 5 > sizeof t->rx) return fail(t, "TLS: record too long");
        take = rl + 5 - t->rxlen;
        if (take > n) take = n;
        memcpy(t->rx + t->rxlen, d, take);
        t->rxlen += take; d += take; n -= take;
        if (t->rxlen < rl + 5) return 0;
        t->rxlen = 0;
        if (one_record(t, t->rx[0], t->rx + 5, rl)) return -1;
    }
    return 0;
}

/* application data out in sealed records of up to 4096 bytes */
void bc_tls_write(bc_tls *t, const uint8_t *d, size_t n)
{
    if (t->state != T_READY) return;
    while (n) {
        size_t take = n < 4096 ? n : 4096;
        sealed(t, REC_APP, d, take);
        d += take;
        n -= take;
    }
}

/* close_notify (warning level 1, description 0), then back to idle */
void bc_tls_close(bc_tls *t)
{
    static const uint8_t cn[2] = { 1, 0 };
    if (t->state == T_READY) sealed(t, REC_ALERT, cn, 2);
    t->state = T_IDLE;
    /* the alert is out (as bytes for the socket): the keys can go */
    bc_wipe(t->priv, sizeof t->priv);
    bc_wipe(t->master, sizeof t->master);
    bc_wipe(t->ckey, sizeof t->ckey);
    bc_wipe(t->skey, sizeof t->skey);
    bc_wipe(t->civ, sizeof t->civ);
    bc_wipe(t->siv, sizeof t->siv);
    bc_wipe(&t->cgcm, sizeof t->cgcm);
    bc_wipe(&t->sgcm, sizeof t->sgcm);
}

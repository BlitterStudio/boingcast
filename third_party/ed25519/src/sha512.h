/* BoingCast modification: orlp's SHA-512 (from LibTomCrypt) is replaced by
 * BoingCast's own src/crypto/bc_sha512.c, which avoids 64-bit arithmetic
 * (the 64-bit version produced wrong hashes when built with vbcc for 68k).
 * The API below is unchanged for sign.c, keypair.c and verify.c. */
#ifndef SHA512_H
#define SHA512_H

#include <stddef.h>
#include "../../../src/crypto/bc_hash.h"

typedef bc_sha512_ctx sha512_context;

int sha512_init(sha512_context *md);
int sha512_final(sha512_context *md, unsigned char *out);
int sha512_update(sha512_context *md, const unsigned char *in, size_t inlen);
int sha512(const unsigned char *message, size_t message_len, unsigned char *out);

#endif

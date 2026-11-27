/* BoingCast modification: the original LibTomCrypt SHA-512 is replaced by
 * thin wrappers around src/crypto/bc_sha512.c (see sha512.h). */
#include "sha512.h"

int sha512_init(sha512_context *md) { if (!md) return 1; bc_sha512_init(md); return 0; }
int sha512_update(sha512_context *md, const unsigned char *in, size_t inlen)
{
    if (!md || (!in && inlen)) return 1;
    bc_sha512_update(md, in, inlen);
    return 0;
}
int sha512_final(sha512_context *md, unsigned char *out)
{
    if (!md || !out) return 1;
    bc_sha512_final(md, out);
    return 0;
}
int sha512(const unsigned char *message, size_t message_len, unsigned char *out)
{
    bc_sha512(message, message_len, out);
    return 0;
}

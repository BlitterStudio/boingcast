/* bc_md5.h - MD5 (RFC 1321), only for RTSP digest authentication (RFC 2617)
 * of password-protected AirPlay 1 receivers. Not used for security: a
 * protocol handshake, not a vault door. */
#ifndef BC_MD5_H
#define BC_MD5_H

#include "../core/bc_types.h"

void bc_md5(const uint8_t *m, size_t len, uint8_t out[16]);
/* 32 lowercase hex digits and a terminating zero. */
void bc_md5_hex(const char *text, char out[33]);
/* n bytes as 2 n lowercase hex digits and a terminating zero. */
void bc_hex(char *out, const uint8_t *in, size_t n);

#endif

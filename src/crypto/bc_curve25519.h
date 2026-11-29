/* bc_curve25519.h - orlp's X25519 and Ed25519 on the 68k field of
 * bc_fe25519.h. Same interfaces and results as the functions of the same
 * name without bc32_ in third_party/ed25519/src. */
#ifndef BC_CURVE25519_H
#define BC_CURVE25519_H

#include <stddef.h>

void bc32_x25519_scalarmult(unsigned char *out, const unsigned char *scalar,
                            const unsigned char *point);
void bc32_x25519_base(unsigned char *out, const unsigned char *scalar);
void bc32_ed25519_create_keypair(unsigned char *public_key, unsigned char *private_key,
                                 const unsigned char *seed);
void bc32_ed25519_sign(unsigned char *signature, const unsigned char *message,
                       size_t message_len, const unsigned char *public_key,
                       const unsigned char *private_key);
int bc32_ed25519_verify(const unsigned char *signature, const unsigned char *message,
                        size_t message_len, const unsigned char *public_key);

#endif

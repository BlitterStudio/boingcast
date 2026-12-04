/* bc_zz9k.h - the ARM of a ZZ9000 as a coprocessor, through the crypto
 * service of zz9k.library: X25519 of the pairing and of Google Cast's TLS,
 * and the stream's ChaCha20-Poly1305 when that pays off. The SRP
 * exponentiation and Ed25519 are not in the service; they stay with the
 * 68k (or a PowerPC). */
#ifndef BC_ZZ9K_H
#define BC_ZZ9K_H

#include "../../crypto/bc_dispatch.h"

/* Opens zz9k.library when there is one and asks the card for its crypto
 * service. Takes only what is still free, so call it after
 * bc_ppc_attach(): X25519 (bc_hash_set_curve_hw) once it gives the known
 * answers of bc_zz9k_kat.h, the stream seal (k->aead_hw) only when it gives
 * the 68k's bytes and beats it, the trip over the Zorro bus included
 * (timed with now_us). A call that fails later hands the work back to the
 * 68k for good. ENV:BoingCast/NoZZ9000 switches it off. Returns BC_TRUE
 * when the ZZ9000 is used. */
bc_bool bc_zz9k_attach(bc_kernels *k, uint64_t (*now_us)(void *ctx), void *ctx);
void bc_zz9k_detach(bc_kernels *k);
/* The name tag for the credits: "ZZ9000 (X25519, ChaCha20-Poly1305)", or
 * "" when not used. */
const char *bc_zz9k_name(void);
/* The scoreboard of the last attach (timings, or why it is not used); ""
 * when there is no zz9k.library. */
const char *bc_zz9k_note(void);

#endif

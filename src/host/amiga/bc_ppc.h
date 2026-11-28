/* bc_ppc.h - the turbo button. The PowerPC of a Phase 5 board (BlizzardPPC,
 * CyberStorm PPC) under WarpOS, drafted as a coprocessor for the heavy
 * sums: the SRP exponentiation, X25519 and Ed25519, and the stream's
 * ChaCha20-Poly1305 when that pays off, while the 68k keeps the beam company. */
#ifndef BC_PPC_H
#define BC_PPC_H

#include "../../crypto/bc_dispatch.h"

/* Opens powerpc.library (WarpOS, V14+) when there is one, loads
 * BoingCast.ppc and checks every operation against the known answers of
 * bc_ppc_kat.h. No trust without proof: SRP (k->modexp_hw) and the curves
 * (bc_hash_set_curve_hw) go to the PowerPC once they pass; the stream seal
 * (k->aead_hw) only when it also beats the 68k, the trip there and back
 * included (timed with now_us). ENV:BoingCast/NoPPC switches it off.
 * Returns BC_TRUE when the PowerPC is used. */
bc_bool bc_ppc_attach(bc_kernels *k, uint64_t (*now_us)(void *ctx), void *ctx);
void bc_ppc_detach(bc_kernels *k);
/* The name tag for the credits: "PowerPC 604e (WarpOS 15.1)", or "" when
 * not used. */
const char *bc_ppc_name(void);
/* The scoreboard of the last attach (timings, or why it is not used); ""
 * when there is no powerpc.library. */
const char *bc_ppc_note(void);

#endif

/* bc_ppc.h - the turbo button. The PowerPC of a Phase 5 board (BlizzardPPC,
 * CyberStorm PPC) under WarpOS, drafted as a coprocessor for the SRP
 * exponentiation while the 68k keeps the beam company. */
#ifndef BC_PPC_H
#define BC_PPC_H

#include "../../crypto/bc_dispatch.h"

/* Opens powerpc.library (WarpOS, V14+) when there is one, loads the PowerPC
 * code, checks it against the 68k kernel on a known vector and times both;
 * when the PowerPC is right and faster, k->modexp_hw points to it. No trust
 * without proof. ENV:BoingCast/NoPPC switches it off. Returns BC_TRUE when
 * it is used. */
bc_bool bc_ppc_attach(bc_kernels *k, uint64_t (*now_us)(void *ctx), void *ctx);
void bc_ppc_detach(bc_kernels *k);
/* The name tag for the credits: "PowerPC 604e (WarpOS 15.1)", or "" when
 * not used. */
const char *bc_ppc_name(void);
/* The scoreboard of the last attach (timings, or why it is not used); ""
 * when there is no powerpc.library. */
const char *bc_ppc_note(void);

#endif

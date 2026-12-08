/* bc_zz9k.h - the ZZ9000 through zz9k.library: the card's crypto service as
 * a coprocessor (src/crypto/bc_zzcrypto.c does the exams), and a lease on
 * the audio fabric's direct ring for mirror mode (src/audio/bc_zzring.c
 * does the protocol). */
#ifndef BC_ZZ9K_H
#define BC_ZZ9K_H

#include <exec/types.h>
#include "../../crypto/bc_dispatch.h"
#include "../../audio/bc_zzring.h"

/* Crypto: open the library, offer what the card advertises, hook in what
 * passes its exam. SetEnv BoingCast/NoZZ9000 1 keeps it out. TRUE when
 * anything is in use. */
bc_bool bc_zz9k_attach(bc_kernels *k, uint64_t (*now_us)(void *), void *ctx);
void bc_zz9k_detach(bc_kernels *k);
/* "ZZ9000 (zz9k.library 2.45)" while in use, else "" */
const char *bc_zz9k_name(void);
/* what the start found (times, or why not), for the log; "" if no card */
const char *bc_zz9k_note(void);
/* which operations run on the card (BC_ZZ_USE_* of bc_zzcrypto.h) */
int bc_zz9k_use(void);

/* Audio: is there a card whose firmware leases 44.1 kHz direct rings? */
bc_bool bc_zzax_present(void);

typedef struct bc_zzax {
    struct Library *base;
    volatile UBYTE *board;
    uint32_t board_size;
    bc_zzgrant g;
    bc_zzring r;
    bc_bool leased;
} bc_zzax;

/* Lease a ring (big-endian samples, else little-endian with a swap; slot
 * 1, else 2). BC_ZZ_LEASE_OK, or with err set BC_ZZ_LEASE_BUSY ("ZZ9000AX
 * in use": ask again in a second) or BC_ZZ_LEASE_NONE ("ZZ9000AX firmware
 * too old", ...). a must be all zero the first time. After BUSY the
 * library stays open for the next try; after NONE everything is closed.
 * Call from the task that will write. */
int bc_zzax_open(bc_zzax *a, char *err, size_t errcap);
/* Give the lease back (always, also after it was lost); the library stays
 * open for the next bc_zzax_open. */
void bc_zzax_drop(bc_zzax *a);
/* Give the lease back and close. */
void bc_zzax_close(bc_zzax *a);

#endif

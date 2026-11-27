/* bc_mirror.h - mirror mode: also play the streamed mix on a local AHI unit. */
#ifndef BC_MIRROR_H
#define BC_MIRROR_H

#include <exec/types.h>
#include "../audio/bc_ring.h"

typedef struct bc_mirror bc_mirror;

/* unit: the ahi.device unit set to the local card. sync: delay by the
 * AirPlay latency so both rooms hear the same moment. NULL on failure. */
bc_mirror *bc_mirror_open(int unit, bc_bool sync);
void bc_mirror_close(bc_mirror *m);
/* The ring boingcast.audio writes the mirror copy into. */
bc_ring *bc_mirror_ring(bc_mirror *m);
ULONG bc_mirror_signal(bc_mirror *m);
/* Start once filled, refill finished requests. */
void bc_mirror_poll(bc_mirror *m);
void bc_mirror_stats(const bc_mirror *m, ULONG *dropped, ULONG *repeated, ULONG *underruns);

#endif

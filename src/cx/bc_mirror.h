/* bc_mirror.h - mirror mode: also play the streamed mix on the Amiga, on an
 * AHI unit or mode, or directly on an AmiGUS card or a ZZ9000AX, with an
 * adjustable delay. Two
 * outputs, one beat: the receiver over the air and the Amiga's own DAC. */
#ifndef BC_MIRROR_H
#define BC_MIRROR_H

#include <exec/types.h>
#include "../audio/bc_ring.h"

typedef struct bc_mirror bc_mirror;

/* output: an ahi.device unit (0-3) set to the local card (the way before
 * 1.0: still read from old settings), BC_MIRROR_AMIGUS, or BC_MIRROR_MODE
 * with an AHI audio mode of the user's choice, played through AHI's own
 * interface (no unit, no AHI preferences in between) */
#define BC_MIRROR_AMIGUS 4
#define BC_MIRROR_MODE   5
/* a ZZ9000AX, through a direct ring on the ZZ9000's audio fabric */
#define BC_MIRROR_ZZ9000 6
/* the fine tuning range, in ms */
#define BC_MIRROR_OFFSET_MIN (-500)
#define BC_MIRROR_OFFSET_MAX 1000

/* sync: delay by the AirPlay latency so both rooms hear the same moment;
 * offset_ms is added (later when positive). NULL on failure, then
 * bc_mirror_error() says why. */
bc_mirror *bc_mirror_open(int output, ULONG mode, bc_bool sync, int offset_ms);
void bc_mirror_close(bc_mirror *m);
/* An AHI mode closed a moment ago may still be in its helper (a driver
 * requester open): TRUE until it is free again. Open the next one after. */
bc_bool bc_mirror_busy(void);
/* An AHI unit opens in the background; TRUE once that failed (then
 * bc_mirror_error() says why). */
bc_bool bc_mirror_failed(const bc_mirror *m);
const char *bc_mirror_error(void);
/* Open, but not playing for now: why ("ZZ9000AX in use": it asks the card
 * again every second by itself), or "" when all is well. */
const char *bc_mirror_waiting(const bc_mirror *m);
/* Change the fine tuning while it plays: takes effect at once. */
void bc_mirror_set_offset(bc_mirror *m, int offset_ms);
/* The ring boingcast.audio writes the mirror copy into. */
bc_ring *bc_mirror_ring(bc_mirror *m);
/* Signal to wait for (AHI); 0 for the AmiGUS (its interrupt) and the
 * ZZ9000AX (its own process). */
ULONG bc_mirror_signal(bc_mirror *m);
/* Start once filled, refill finished requests (AHI; a no-op otherwise). */
void bc_mirror_poll(bc_mirror *m);
/* The drift counters: frames dropped, frames repeated, blocks that ran dry. */
void bc_mirror_stats(const bc_mirror *m, ULONG *dropped, ULONG *repeated, ULONG *underruns);

#endif

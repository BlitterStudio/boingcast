/* bc_mirror_core.h - the timing brain of mirror mode, no hardware attached:
 * the ring the gateway driver fills, the delay before the local sound
 * starts, the user's fine tuning, and the drift correction. Portable C,
 * proven on the PC (tests/test_mirror.c) before it ever touches a card;
 * src/cx/bc_mirror.c bolts it onto one. */
#ifndef BC_MIRROR_CORE_H
#define BC_MIRROR_CORE_H

#include "bc_ring.h"

#define BC_MC_RATE        44100L
/* the sender's latency, 22050 + 44100 frames, and the stream's cushion */
#define BC_MC_SYNC_DELAY  (66150L + (long)BC_RING_CUSHION)
#define BC_MC_WINDOW      2205UL    /* drift window around the target (50 ms) */

typedef struct bc_mirror_core {
    bc_ring ring;
    bc_bool sync;                   /* in step with the receiver, else at once */
    long offset;                    /* the user's fine tuning, frames */
    uint32_t downstream;            /* frames the output holds after the ring */
    uint32_t least, most;           /* bounds of the target */
    volatile uint32_t target;       /* ring fill just before a block is taken */
    volatile long jump;             /* > 0: silence to put in, < 0: frames to skip */
    volatile bc_bool started;       /* the ring reached the target */
    uint32_t dropped, repeated, underruns;
} bc_mirror_core;

/* storage: capacity_pow2 frames. downstream: what the output buffers after
 * the ring; least: the smallest target that keeps it fed. */
void bc_mirror_core_init(bc_mirror_core *c, uint32_t *storage, uint32_t capacity_pow2,
                         bc_bool sync, int offset_ms, uint32_t downstream, uint32_t least);
/* New fine tuning; while playing it is heard at once (silence or a skip),
 * no waiting for the drift correction to crawl there. */
void bc_mirror_core_set_offset(bc_mirror_core *c, int offset_ms);
/* The output starts anew or stands still (its own buffer empty or not
 * taking): keep the newest sound, exactly the target's worth, so the next
 * take is in step. With less than the target in the ring it starts over
 * (silence until the target is reached). Call from where the takes come. */
void bc_mirror_core_resync(bc_mirror_core *c);
/* n frames for the output (always n: silence where there is nothing). The
 * beat waits for no one, so this never comes back short. */
void bc_mirror_core_take(bc_mirror_core *c, uint32_t *dst, uint32_t n);

#endif

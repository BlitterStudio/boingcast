/* bc_ring.h - single-producer single-consumer ring of stereo frames.
 *
 * The AHI slave task writes, the engine reads, and they never have to talk.
 * Only the writer moves head, only the reader moves tail; 32-bit aligned
 * stores are atomic on the 68k, so no lock is needed. Capacity is a power
 * of two, so the index wrap is one AND.
 */
#ifndef BC_RING_H
#define BC_RING_H

#include "../core/bc_types.h"

typedef struct bc_ring {
    uint32_t *frames;            /* one long per frame: L16 | R16, one move.l each */
    uint32_t mask;               /* capacity - 1 */
    volatile uint32_t head;      /* written by the producer */
    volatile uint32_t tail;      /* written by the consumer */
    /* the consumer's alone (the AHI driver knows only the fields above): */
    uint32_t cushion;            /* frames bc_ring_take waits for, 0 = none */
    uint32_t last;               /* fill at its last try */
    uint16_t same;               /* tries without a change */
    bc_bool primed;              /* the cushion was reached */
} bc_ring;

void bc_ring_init(bc_ring *r, uint32_t *storage, uint32_t capacity_pow2);
uint32_t bc_ring_fill(const bc_ring *r);
uint32_t bc_ring_write(bc_ring *r, const uint32_t *src, uint32_t count);
uint32_t bc_ring_read(bc_ring *r, uint32_t *dst, uint32_t count);
/* As bc_ring_read, with a cushion: at the start and after running dry,
 * nothing until the cushion is there, so that a live source (an AHI program)
 * may be a little late without a gap each time. What a source leaves behind
 * when it stops short of the cushion still comes, a moment later. */
uint32_t bc_ring_take(bc_ring *r, uint32_t *dst, uint32_t count);
/* Consumer side: drop what is in the ring (up to count frames). */
void bc_ring_skip(bc_ring *r, uint32_t count);
void bc_ring_rest(bc_ring *r);   /* a new stream: the cushion counts again */
/* 100 ms: more than an AHI pass plus the sender's 20 ms tick */
#define BC_RING_CUSHION 4410UL

#endif

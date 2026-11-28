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
} bc_ring;

void bc_ring_init(bc_ring *r, uint32_t *storage, uint32_t capacity_pow2);
uint32_t bc_ring_fill(const bc_ring *r);
uint32_t bc_ring_write(bc_ring *r, const uint32_t *src, uint32_t count);
uint32_t bc_ring_read(bc_ring *r, uint32_t *dst, uint32_t count);

#endif

/* bc_ring.c - the lock-free conveyor belt between AHI's mixer and the
 * streamer. One writer, one reader, a power-of-two ring and not a single
 * semaphore in sight. Frames go in and out in at most two runs (up to the
 * end of the storage, then from its start) instead of one masked index per
 * frame: on a 68020 every cycle counts. */
#include "bc_ring.h"
#include <string.h>

/* Point the ring at its storage (capacity must be a power of two). */
void bc_ring_init(bc_ring *r, uint32_t *storage, uint32_t capacity_pow2)
{
    r->frames = storage;
    r->mask = capacity_pow2 - 1;
    r->head = 0;
    r->tail = 0;
    r->cushion = 0;
    bc_ring_rest(r);
}

uint32_t bc_ring_fill(const bc_ring *r)
{
    return r->head - r->tail;   /* unsigned wrap-around: no branch, no tears */
}

/* Producer side: copy up to count frames in, clipped to the free space.
 * Two memcpy runs at most, then head moves. Returns the frames taken. */
uint32_t bc_ring_write(bc_ring *r, const uint32_t *src, uint32_t count)
{
    uint32_t head = r->head;
    uint32_t space = (r->mask + 1) - (head - r->tail);
    uint32_t i, first;

    if (count > space)
        count = space;
    i = head & r->mask;
    first = r->mask + 1 - i;
    if (first > count) first = count;
    memcpy(r->frames + i, src, (size_t)first * 4);
    if (count > first) memcpy(r->frames, src + first, (size_t)(count - first) * 4);
    r->head = head + count;     /* publish only after the data has landed */
    return count;
}

/* Consumer side, the mirror image: up to count frames out, clipped to what
 * is there, then tail moves. Returns the frames delivered. */
uint32_t bc_ring_read(bc_ring *r, uint32_t *dst, uint32_t count)
{
    uint32_t tail = r->tail;
    uint32_t avail = r->head - tail;
    uint32_t i, first;

    if (count > avail)
        count = avail;
    i = tail & r->mask;
    first = r->mask + 1 - i;
    if (first > count) first = count;
    memcpy(dst, r->frames + i, (size_t)first * 4);
    if (count > first) memcpy(dst + first, r->frames, (size_t)(count - first) * 4);
    r->tail = tail + count;
    return count;
}

void bc_ring_skip(bc_ring *r, uint32_t count)
{
    uint32_t tail = r->tail, avail = r->head - tail;
    r->tail = tail + (count < avail ? count : avail);
}

void bc_ring_rest(bc_ring *r)
{
    r->primed = BC_FALSE;
    r->last = 0;
    r->same = 0;
}

#define STALE 32                /* tries with the same fill: the source stopped */

uint32_t bc_ring_take(bc_ring *r, uint32_t *dst, uint32_t count)
{
    uint32_t got;
    if (r->cushion && !r->primed) {
        uint32_t fill = bc_ring_fill(r);
        r->same = fill && fill == r->last ? (uint16_t)(r->same + 1) : 0;
        r->last = fill;
        if (fill < r->cushion && r->same < STALE) return 0;
        r->primed = BC_TRUE;
    }
    got = bc_ring_read(r, dst, count);
    if (got < count) bc_ring_rest(r);
    return got;
}

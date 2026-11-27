/* bc_ring.c - single-producer single-consumer frame ring. Frames are
 * copied in at most two runs (up to the end of the storage, then from its
 * start) instead of one masked index per frame. */
#include "bc_ring.h"
#include <string.h>

void bc_ring_init(bc_ring *r, uint32_t *storage, uint32_t capacity_pow2)
{
    r->frames = storage;
    r->mask = capacity_pow2 - 1;
    r->head = 0;
    r->tail = 0;
}

uint32_t bc_ring_fill(const bc_ring *r)
{
    return r->head - r->tail;   /* wraps correctly in unsigned arithmetic */
}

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
    r->head = head + count;     /* publish after the data is written */
    return count;
}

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

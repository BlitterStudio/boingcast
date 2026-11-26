/* bc_ring.c - single-producer single-consumer frame ring. */
#include "bc_ring.h"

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
    uint32_t i;

    if (count > space)
        count = space;
    for (i = 0; i < count; i++)
        r->frames[(head + i) & r->mask] = src[i];
    r->head = head + count;     /* publish after the data is written */
    return count;
}

uint32_t bc_ring_read(bc_ring *r, uint32_t *dst, uint32_t count)
{
    uint32_t tail = r->tail;
    uint32_t avail = r->head - tail;
    uint32_t i;

    if (count > avail)
        count = avail;
    for (i = 0; i < count; i++)
        dst[i] = r->frames[(tail + i) & r->mask];
    r->tail = tail + count;
    return count;
}

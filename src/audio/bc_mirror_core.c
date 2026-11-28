/* bc_mirror_core.c - see bc_mirror_core.h.
 *
 * The delay: in step, the local sound waits as long as the receiver
 * buffers (the sender's 1.5 s); at once, as little as the output needs. The
 * user's fine tuning is added. Both become the target: the ring's fill
 * just before a block is taken (the output's own buffer is subtracted).
 * Changing the fine tuning while playing puts silence in or skips frames,
 * so it is heard at once. The local card's crystal and the sender's clock
 * drift apart by a few ppm: when the fill leaves its window around the
 * target, one frame per block is dropped or repeated, and the card's clock
 * stays the master of the local output. When the program stops feeding (a
 * pause, the next track), a frame per block would take hours to win the
 * delay back, so it starts over and waits for the full delay again. */
#include <string.h>
#include "bc_mirror_core.h"

static void set_target(bc_mirror_core *c)
{
    long total = (c->sync ? BC_MC_SYNC_DELAY : 0) + c->offset;
    long t = total - (long)c->downstream;
    if (t < (long)c->least) t = (long)c->least;
    if (t > (long)c->most) t = (long)c->most;
    c->target = (uint32_t)t;
}

void bc_mirror_core_init(bc_mirror_core *c, uint32_t *storage, uint32_t capacity_pow2,
                         bc_bool sync, int offset_ms, uint32_t downstream, uint32_t least)
{
    memset(c, 0, sizeof *c);
    bc_ring_init(&c->ring, storage, capacity_pow2);
    c->sync = sync;
    c->offset = (long)offset_ms * BC_MC_RATE / 1000;
    c->downstream = downstream;
    c->least = least;
    c->most = capacity_pow2 - 4 * BC_MC_WINDOW;
    set_target(c);
}

void bc_mirror_core_set_offset(bc_mirror_core *c, int offset_ms)
{
    uint32_t old = c->target;
    c->offset = (long)offset_ms * BC_MC_RATE / 1000;
    set_target(c);
    if (c->started)
        c->jump += (long)c->target - (long)old;
}

void bc_mirror_core_take(bc_mirror_core *c, uint32_t *dst, uint32_t n)
{
    uint32_t i = 0, have, want, got, rest;
    if (!c->started) {
        if (bc_ring_fill(&c->ring) < c->target) {
            memset(dst, 0, n * 4);
            return;
        }
        c->started = BC_TRUE;
        c->jump = 0;
    }
    if (c->jump > 0) {                      /* later: silence in front */
        uint32_t k = (uint32_t)c->jump < n ? (uint32_t)c->jump : n;
        memset(dst, 0, k * 4);
        c->jump -= (long)k;
        i = k;
    }
    while (c->jump < 0) {                   /* earlier: skip */
        uint32_t k = (uint32_t)(-c->jump) < n ? (uint32_t)(-c->jump) : n;
        k = bc_ring_read(&c->ring, dst, k);
        if (!k) break;
        c->jump += (long)k;
    }
    if (i == n) return;
    rest = n - i;
    want = rest;
    have = bc_ring_fill(&c->ring);
    if (have > c->target + BC_MC_WINDOW) { want++; c->dropped++; }               /* card slower */
    else if (have + BC_MC_WINDOW < c->target && have >= want && want > 1) { want--; c->repeated++; }
    if (want > rest) {                      /* one more than fits: read it, drop the last */
        got = bc_ring_read(&c->ring, dst + i, rest);
        if (got == rest) {
            uint32_t spare;
            bc_ring_read(&c->ring, &spare, 1);
        }
    } else {
        got = bc_ring_read(&c->ring, dst + i, want);
        if (want < rest && got == want && got) { dst[i + got] = dst[i + got - 1]; got++; }
    }
    if (got < rest) {
        c->underruns++;
        memset(dst + i + got, 0, (rest - got) * 4);
        if (got < rest / 2) c->started = BC_FALSE;
    }
}

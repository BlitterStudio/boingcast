/* bc_zzring.c - the producer side of a ZZ9000 audio-fabric direct ring.
 * See bc_zzring.h. Written from the ZZ9000 SDK documentation; the field
 * offsets are those of ZZ9KAudioRingAcquirePayload, ...ResultPayload,
 * ...ProducerLine and ...FirmwareLine in the SDK's abi.h (MIT). */
#include <string.h>
#include "bc_zzring.h"

/* the producer line at ctl + 0, the card's line at ctl + 64 */
#define PL_SEQ   0
#define PL_GEN   4
#define PL_WR_HI 8
#define PL_WR_LO 12
#define PL_BEAT  16
#define PL_FLAGS 20
#define FL       64
#define FL_SEQ   (FL + 0)
#define FL_GEN   (FL + 4)
#define FL_CR_HI (FL + 8)
#define FL_CR_LO (FL + 12)
#define FL_STAT  (FL + 16)

void bc_zz_st32(volatile uint8_t *p, uint32_t v)
{
#ifdef BC_AMIGA
    *(volatile uint32_t *)p = v;            /* big-endian already: one move.l */
#else
    uint8_t b[4];
    uint32_t w;
    b[0] = (uint8_t)(v >> 24); b[1] = (uint8_t)(v >> 16);
    b[2] = (uint8_t)(v >> 8);  b[3] = (uint8_t)v;
    memcpy(&w, b, 4);
    *(volatile uint32_t *)(volatile void *)p = w;
#endif
}

uint32_t bc_zz_ld32(const volatile uint8_t *p)
{
#ifdef BC_AMIGA
    return *(const volatile uint32_t *)p;
#else
    uint32_t w = *(const volatile uint32_t *)(const volatile void *)p;
    uint8_t b[4];
    memcpy(b, &w, 4);
    return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
#endif
}

static void put(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)v;
}

static uint32_t get(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

void bc_zzring_acquire_payload(uint8_t p[BC_ZZ_PAYLOAD], uint32_t slot, uint32_t rate, bc_bool be)
{
    memset(p, 0, BC_ZZ_PAYLOAD);
    put(p + 0, slot);
    put(p + 4, BC_ZZ_IDENTITY);
    put(p + 8, 128);                        /* unity gain */
    put(p + 12, BC_ZZ_ACQ_SOURCE_RATE | (be ? BC_ZZ_ACQ_S16BE : 0));
    put(p + 16, rate);
}

void bc_zzring_release_payload(uint8_t p[BC_ZZ_PAYLOAD], const bc_zzgrant *g)
{
    memset(p, 0, BC_ZZ_PAYLOAD);
    put(p + 0, g->slot);
    put(p + 4, g->generation);
}

/* The card's word is checked, not trusted: a grant that points outside the
 * board would have us write over somebody else's memory. */
int bc_zzring_grant(bc_zzgrant *g, const uint8_t p[BC_ZZ_PAYLOAD], uint32_t board_size,
                    uint32_t rate, bc_bool be)
{
    uint32_t period_bytes = get(p + 20), period_us = get(p + 24), gain = get(p + 32);
    uint64_t ring_end, ctl_end;
    g->slot = get(p + 0);
    g->generation = get(p + 4);
    g->ring_offset = get(p + 8);
    g->ring_capacity = get(p + 12);
    g->control_offset = get(p + 16);
    g->contract = get(p + 28);
    g->slot_count = get(p + 36);
    g->flags = get(p + 40);
    g->rate = get(p + 44);
    if (g->slot_count < 1 || g->slot_count > 2 || g->slot < 1 || g->slot > g->slot_count)
        return -1;
    if (!g->generation || period_bytes != BC_ZZ_PERIOD_BYTES || period_us != BC_ZZ_PERIOD_US)
        return -1;
    if (gain > 255 || (g->flags & ~(BC_ZZ_RES_GAIN_BOUNDED | BC_ZZ_RES_ZORRO2)))
        return -1;
    if (g->contract != (be ? BC_ZZ_CONTRACT_RATE_BE : BC_ZZ_CONTRACT_RATE_LE) || g->rate != rate)
        return -1;
    if (!g->ring_capacity || g->ring_capacity % BC_ZZ_PERIOD_BYTES || (g->ring_offset & 3) ||
        (g->control_offset & 63))
        return -1;
    ring_end = (uint64_t)g->ring_offset + g->ring_capacity;
    ctl_end = (uint64_t)g->control_offset + BC_ZZ_CONTROL_SIZE;
    if (ring_end > board_size || ctl_end > board_size)
        return -1;
    if (g->ring_offset < ctl_end && g->control_offset < ring_end)    /* overlap */
        return -1;
    return 0;
}

void bc_zzring_init(bc_zzring *r, volatile uint8_t *board, const bc_zzgrant *g,
                    void (*sync)(void *, volatile void *, uint32_t, int), void *sync_ctx)
{
    memset(r, 0, sizeof *r);
    r->ring = board + g->ring_offset;
    r->ctl = board + g->control_offset;
    r->cap = g->ring_capacity;
    r->generation = g->generation;
    r->swap = g->contract == BC_ZZ_CONTRACT_RATE_LE;
    r->sync = sync;
    r->sync_ctx = sync_ctx;
    bc_zzring_publish(r);                   /* cursor 0: LEASED becomes ACTIVE */
}

int bc_zzring_poll(bc_zzring *r, uint32_t *queued)
{
    uint32_t s1, s2, gen = 0, hi = 0, lo = 0, st = 0;
    uint64_t cr;
    int tries;
    for (tries = 0; tries < 4; tries++) {
        if (r->sync) r->sync(r->sync_ctx, r->ctl + FL, 64, 0);
        s1 = bc_zz_ld32(r->ctl + FL_SEQ);
        if (s1 & 1) continue;
        gen = bc_zz_ld32(r->ctl + FL_GEN);
        hi = bc_zz_ld32(r->ctl + FL_CR_HI);
        lo = bc_zz_ld32(r->ctl + FL_CR_LO);
        st = bc_zz_ld32(r->ctl + FL_STAT);
        s2 = bc_zz_ld32(r->ctl + FL_SEQ);
        if (s1 == s2) break;
    }
    if (tries == 4)
        return 1;
    if (!s1 && !gen && !hi && !lo && !st) {     /* the card has not written its line yet */
        cr = 0;
    } else {
        if (gen != r->generation || st != BC_ZZ_ST_OK)
            return -1;
        cr = (uint64_t)hi << 32 | lo;
        if (cr > r->wr || r->wr - cr > r->cap)
            return -1;
    }
    r->credit = cr;
    *queued = (uint32_t)(r->wr - cr);
    return 0;
}

uint32_t bc_zzring_room(const bc_zzring *r)
{
    return (r->cap - (uint32_t)(r->wr - r->credit)) / 4;
}

void bc_zzring_write(bc_zzring *r, const uint32_t *frames, uint32_t n)
{
    uint32_t off = r->at, start = off, i;
    for (i = 0; i < n; i++) {
        uint32_t v = frames[i];
        if (r->swap)                        /* each 16-bit sample little-endian */
            v = (v & 0xFF00FF00UL) >> 8 | (v & 0x00FF00FFUL) << 8;
        bc_zz_st32(r->ring + off, v);
        off += 4;
        if (off == r->cap) {
            if (r->sync) r->sync(r->sync_ctx, r->ring + start, off - start, 1);
            off = start = 0;
        }
    }
    if (r->sync && off > start) r->sync(r->sync_ctx, r->ring + start, off - start, 1);
    r->at = off;
    r->wr += (uint64_t)n * 4;
}

void bc_zzring_publish(bc_zzring *r)
{
    uint32_t next = (r->seq + 2) & ~1UL;
    bc_zz_st32(r->ctl + PL_SEQ, next | 1);
    bc_zz_st32(r->ctl + PL_GEN, r->generation);
    bc_zz_st32(r->ctl + PL_WR_HI, (uint32_t)(r->wr >> 32));
    bc_zz_st32(r->ctl + PL_WR_LO, (uint32_t)r->wr);
    bc_zz_st32(r->ctl + PL_BEAT, ++r->heartbeat);
    bc_zz_st32(r->ctl + PL_FLAGS, 0);
    bc_zz_st32(r->ctl + PL_SEQ, next);
    r->seq = next;
    if (r->sync) r->sync(r->sync_ctx, r->ctl, 64, 1);
}

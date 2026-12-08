/* test_zzring.c - the ZZ9000 direct-ring producer against a simulated card:
 * grant checks, the control lines, credits, the wrap, both sample orders,
 * and the ways a lease is lost. The card here plays by the documented
 * rules: whole 882-frame periods per 20 ms tick at 44.1 kHz, revoke after
 * 2 s without a heartbeat, fault on a cursor that runs backwards or more
 * than a ring ahead. */
#include "bc_test.h"
#include "../src/audio/bc_zzring.h"

#define BOARD   (256u * 1024u)
#define RING_AT 0x10000u
#define CTL_AT  0x8000u
#define CAP     (16u * 3840u)
#define SRC_PERIOD (882u * 4u)

static uint32_t board_words[BOARD / 4];
#define board ((uint8_t *)board_words)

static uint8_t played[1u << 20];
static uint32_t played_len;

/* the card's view */
typedef struct {
    uint32_t gen, status, seq, last_beat, still_ms;
    uint64_t consumed, last_wr;
    int seen;
} card;

static uint32_t rd(const uint8_t *p) { return bc_zz_ld32(p); }

static void card_publish(card *c)
{
    uint8_t *f = board + CTL_AT + 64;
    c->seq = (c->seq + 2) & ~1u;
    bc_zz_st32(f + 0, c->seq | 1);
    bc_zz_st32(f + 4, c->gen);
    bc_zz_st32(f + 8, (uint32_t)(c->consumed >> 32));
    bc_zz_st32(f + 12, (uint32_t)c->consumed);
    bc_zz_st32(f + 16, c->status);
    bc_zz_st32(f + 0, c->seq);
}

/* one 20 ms period of the card */
static void card_tick(card *c)
{
    const uint8_t *pl = board + CTL_AT;
    uint32_t s1 = rd(pl), gen = rd(pl + 4), beat = rd(pl + 16);
    uint64_t wr = (uint64_t)rd(pl + 8) << 32 | rd(pl + 12);
    if (c->status) return;
    if (!(s1 & 1) && s1 == rd(pl) && gen == c->gen) {
        if (c->seen && wr < c->last_wr) { c->status = BC_ZZ_ST_CURSOR; card_publish(c); return; }
        if (wr - c->consumed > CAP) { c->status = BC_ZZ_ST_CURSOR; card_publish(c); return; }
        if (!c->seen || beat != c->last_beat) c->still_ms = 0;
        c->seen = 1;
        c->last_beat = beat;
        c->last_wr = wr;
    }
    c->still_ms += 20;
    if (c->still_ms >= 2000) { c->status = BC_ZZ_ST_HEARTBEAT; card_publish(c); return; }
    if (c->last_wr - c->consumed >= SRC_PERIOD) {
        uint32_t i, at = (uint32_t)(c->consumed % CAP);
        for (i = 0; i < SRC_PERIOD; i++) {
            if (played_len < sizeof played) played[played_len++] = board[RING_AT + at];
            if (++at == CAP) at = 0;
        }
        c->consumed += SRC_PERIOD;
    }
    card_publish(c);
}

static void grant_bytes(uint8_t *p, uint32_t contract)
{
    static const uint32_t w[12] = { 1, 77, RING_AT, CAP, CTL_AT, 3840, 20000, 0, 128, 2, 0, 44100 };
    int i;
    for (i = 0; i < 12; i++) {
        uint32_t v = i == 7 ? contract : w[i];
        p[i * 4] = (uint8_t)(v >> 24); p[i * 4 + 1] = (uint8_t)(v >> 16);
        p[i * 4 + 2] = (uint8_t)(v >> 8); p[i * 4 + 3] = (uint8_t)v;
    }
}

static int syncs;
static void sync_count(void *ctx, volatile void *p, uint32_t n, int to_card)
{
    (void)ctx; (void)p; (void)n; (void)to_card;
    syncs++;
}

static void grant_tests(void)
{
    uint8_t p[48], q[48];
    bc_zzgrant g;
    int i;
    bc_zzring_acquire_payload(p, 2, 44100, BC_TRUE);
    BC_CHECK(p[3] == 2 && p[7] == 3 && p[11] == 128 && p[15] == 3 && p[17] == 0 && p[18] == 0xAC && p[19] == 0x44);
    bc_zzring_acquire_payload(p, 1, 44100, BC_FALSE);
    BC_CHECK(p[3] == 1 && p[15] == 1);
    grant_bytes(p, BC_ZZ_CONTRACT_RATE_BE);
    BC_CHECK(bc_zzring_grant(&g, p, BOARD, 44100, BC_TRUE) == 0 && g.slot == 1 && g.generation == 77 &&
             g.ring_capacity == CAP && g.ring_offset == RING_AT && g.control_offset == CTL_AT);
    BC_CHECK(bc_zzring_grant(&g, p, BOARD, 44100, BC_FALSE) != 0);    /* asked for LE, got BE */
    BC_CHECK(bc_zzring_grant(&g, p, BOARD, 48000, BC_TRUE) != 0);     /* other rate */
    BC_CHECK(bc_zzring_grant(&g, p, RING_AT + CAP - 4, 44100, BC_TRUE) != 0);   /* ring off the board */
    {   /* each word spoilt in turn: slot, generation, alignment, geometry, flags */
        static const struct { int at; uint32_t v; } bad[] = {
            { 0, 0 }, { 0, 3 }, { 4, 0 }, { 8, RING_AT + 2 }, { 12, CAP + 4 }, { 16, CTL_AT + 8 },
            { 16, RING_AT + 64 }, { 20, 3528 }, { 24, 10000 }, { 32, 300 }, { 36, 3 }, { 40, 4 }
        };
        int ok = 1;
        for (i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++) {
            memcpy(q, p, 48);
            q[bad[i].at] = (uint8_t)(bad[i].v >> 24); q[bad[i].at + 1] = (uint8_t)(bad[i].v >> 16);
            q[bad[i].at + 2] = (uint8_t)(bad[i].v >> 8); q[bad[i].at + 3] = (uint8_t)bad[i].v;
            if (bc_zzring_grant(&g, q, BOARD, 44100, BC_TRUE) == 0) { ok = 0; printf("# bad %d passed\n", i); }
        }
        BC_CHECK(ok);
    }
    bc_zzring_release_payload(q, &g);
    BC_CHECK(q[3] == 1 && q[7] == 77 && q[11] == 0);
}

/* stream n source periods of a ramp, keeping up to `ahead` bytes on the
 * card; returns the frames written */
static uint32_t stream(bc_zzring *r, card *c, uint32_t ticks, uint32_t ahead, uint32_t *next)
{
    uint32_t t, written = 0, buf[1024];
    for (t = 0; t < ticks; t++) {
        uint32_t queued, room, n, i;
        if (bc_zzring_poll(r, &queued) != 0) return written;
        room = bc_zzring_room(r);
        n = queued < ahead ? (ahead - queued) / 4 : 0;
        if (n > room) n = room;
        while (n) {
            uint32_t k = n > 1024 ? 1024 : n;
            for (i = 0; i < k; i++, (*next)++)
                buf[i] = (uint32_t)(*next * 2u) << 16 | (uint16_t)(*next * 2u + 1u);
            bc_zzring_write(r, buf, k);
            written += k;
            n -= k;
        }
        bc_zzring_publish(r);
        card_tick(c);
    }
    return written;
}

static int played_matches(uint32_t frames, bc_bool swap)
{
    uint32_t i;
    for (i = 0; i < frames && (i + 1) * 4 <= played_len; i++) {
        uint16_t l = (uint16_t)(i * 2u), rr = (uint16_t)(i * 2u + 1u);
        const uint8_t *b = played + i * 4;
        uint16_t gl = swap ? (uint16_t)(b[1] << 8 | b[0]) : (uint16_t)(b[0] << 8 | b[1]);
        uint16_t gr = swap ? (uint16_t)(b[3] << 8 | b[2]) : (uint16_t)(b[2] << 8 | b[3]);
        if (gl != l || gr != rr) { printf("# frame %lu: %04x %04x\n", (unsigned long)i, gl, gr); return 0; }
    }
    return i == frames;
}

static void run_stream(uint32_t contract)
{
    uint8_t p[48];
    bc_zzgrant g;
    bc_zzring r;
    card c;
    uint32_t next = 0, queued;
    memset(board_words, 0, sizeof board_words);
    memset(&c, 0, sizeof c);
    played_len = 0;
    c.gen = 77;
    grant_bytes(p, contract);
    BC_CHECK(bc_zzring_grant(&g, p, BOARD, 44100, contract == BC_ZZ_CONTRACT_RATE_BE) == 0);
    syncs = 0;
    bc_zzring_init(&r, board, &g, sync_count, NULL);
    BC_CHECK(syncs == 1 && rd(board + CTL_AT + 4) == 77 && (rd(board + CTL_AT) & 1) == 0);
    /* before the card's first line: everything written counts as queued */
    BC_CHECK(bc_zzring_poll(&r, &queued) == 0 && queued == 0 && bc_zzring_room(&r) == CAP / 4);
    /* 200 ticks (4 s, several laps of the ring), 8 periods ahead */
    stream(&r, &c, 200, 8 * SRC_PERIOD, &next);
    BC_CHECK(c.status == BC_ZZ_ST_OK);
    BC_CHECK(played_len >= 190 * SRC_PERIOD);
    BC_CHECK(played_matches(played_len / 4, contract == BC_ZZ_CONTRACT_RATE_LE));
    BC_CHECK(bc_zzring_poll(&r, &queued) == 0 && queued <= 8 * SRC_PERIOD + SRC_PERIOD);
    /* the heartbeat stands still for 2 s: revoked, and the producer sees it */
    {
        int t;
        for (t = 0; t < 101; t++) card_tick(&c);
    }
    BC_CHECK(c.status == BC_ZZ_ST_HEARTBEAT);
    BC_CHECK(bc_zzring_poll(&r, &queued) == -1);
}

static void lost_tests(void)
{
    uint8_t p[48];
    bc_zzgrant g;
    bc_zzring r;
    card c;
    uint32_t next = 0, queued;
    memset(board_words, 0, sizeof board_words);
    memset(&c, 0, sizeof c);
    c.gen = 77;
    grant_bytes(p, BC_ZZ_CONTRACT_RATE_BE);
    bc_zzring_grant(&g, p, BOARD, 44100, BC_TRUE);
    bc_zzring_init(&r, board, &g, NULL, NULL);
    stream(&r, &c, 10, 4 * SRC_PERIOD, &next);
    BC_CHECK(bc_zzring_poll(&r, &queued) == 0);
    /* a line in the middle of being written: try again later */
    bc_zz_st32(board + CTL_AT + 64, c.seq | 1);
    BC_CHECK(bc_zzring_poll(&r, &queued) == 1);
    bc_zz_st32(board + CTL_AT + 64, c.seq);
    BC_CHECK(bc_zzring_poll(&r, &queued) == 0);
    /* the slot went to somebody else: another generation */
    c.gen = 78;
    card_publish(&c);
    BC_CHECK(bc_zzring_poll(&r, &queued) == -1);
    c.gen = 77;
    card_publish(&c);
    BC_CHECK(bc_zzring_poll(&r, &queued) == 0);
    /* a cursor fault reported by the card */
    c.status = BC_ZZ_ST_CURSOR;
    card_publish(&c);
    BC_CHECK(bc_zzring_poll(&r, &queued) == -1);
    /* credit beyond what was written is a lie: lost */
    c.status = 0;
    c.consumed = r.wr + 4;
    card_publish(&c);
    BC_CHECK(bc_zzring_poll(&r, &queued) == -1);
}

int main(void)
{
    grant_tests();
    run_stream(BC_ZZ_CONTRACT_RATE_BE);
    run_stream(BC_ZZ_CONTRACT_RATE_LE);
    lost_tests();
    return bc_test_done();
}

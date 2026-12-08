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
    {   /* each word we rely on spoilt in turn: slot, generation, alignment, geometry, contract, rate */
        static const struct { int at; uint32_t v; } bad[] = {
            { 0, 0 }, { 0, 3 }, { 4, 0 }, { 8, RING_AT + 2 }, { 12, CAP + 4 }, { 16, CTL_AT + 8 },
            { 16, RING_AT + 64 }, { 20, 3528 }, { 28, 1 }, { 44, 48000 }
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
    {   /* words we have no use for may say anything: slot count, period time, gain, flags */
        memcpy(q, p, 48);
        q[27] = 1; q[35] = 200; q[39] = 9; q[43] = 0x80;
        BC_CHECK(bc_zzring_grant(&g, q, BOARD, 44100, BC_TRUE) == 0);
        q[11] = 2;      /* ring at an odd place: says so */
        BC_CHECK(bc_zzring_grant(&g, q, BOARD, 44100, BC_TRUE) == BC_ZZ_GRANT_GEOMETRY);
        bc_zzring_grant(&g, p, BOARD, 44100, BC_TRUE);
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
    /* ... and so is credit that runs backwards */
    c.consumed = r.credit - SRC_PERIOD;
    card_publish(&c);
    BC_CHECK(bc_zzring_poll(&r, &queued) == -1);
    /* the control block cleared after it was alive: the slot was leased
     * anew (or the card reset), ours is gone */
    memset(board + CTL_AT + 64, 0, 64);
    BC_CHECK(bc_zzring_poll(&r, &queued) == -1);
}

/* a card that stops: its line stays valid but gives no more credit, or is
 * never written at all, or stays torn */
static void stall_tests(void)
{
    uint8_t p[48];
    bc_zzgrant g;
    bc_zzring r;
    card c;
    uint32_t next = 0, queued, i;
    int rc = 0;
    memset(board_words, 0, sizeof board_words);
    memset(&c, 0, sizeof c);
    c.gen = 77;
    grant_bytes(p, BC_ZZ_CONTRACT_RATE_BE);
    bc_zzring_grant(&g, p, BOARD, 44100, BC_TRUE);
    bc_zzring_init(&r, board, &g, NULL, NULL);
    BC_CHECK(r.period == SRC_PERIOD && r.stall_max == 200);
    stream(&r, &c, 10, 4 * SRC_PERIOD, &next);
    /* the card's clock stands: the poll that still sees its last step and
     * 200 more are borne, the next is not */
    for (i = 0; i < 201 && rc == 0; i++) rc = bc_zzring_poll(&r, &queued);
    BC_CHECK(rc == 0 && i == 201);
    BC_CHECK(bc_zzring_poll(&r, &queued) == -1);
    /* an empty ring gives no credit either, and that is no stall */
    memset(board_words, 0, sizeof board_words);
    memset(&c, 0, sizeof c);
    c.gen = 77;
    bc_zzring_init(&r, board, &g, NULL, NULL);
    card_tick(&c);
    for (i = 0, rc = 0; i < 1000 && rc == 0; i++) rc = bc_zzring_poll(&r, &queued);
    BC_CHECK(rc == 0 && queued == 0);
    /* a card that never writes its line */
    memset(board_words, 0, sizeof board_words);
    bc_zzring_init(&r, board, &g, NULL, NULL);
    for (i = 0, rc = 0; i < 200 && rc == 0; i++) rc = bc_zzring_poll(&r, &queued);
    BC_CHECK(rc == 0 && bc_zzring_poll(&r, &queued) == -1);
    /* a line that stays half written */
    memset(board_words, 0, sizeof board_words);
    bc_zzring_init(&r, board, &g, NULL, NULL);
    bc_zz_st32(board + CTL_AT + 64, 3);
    for (i = 0, rc = 1; i < 200 && rc == 1; i++) rc = bc_zzring_poll(&r, &queued);
    BC_CHECK(rc == 1 && bc_zzring_poll(&r, &queued) == -1);
    /* far beyond 4 GiB written (6.8 hours): cursors stay 64 bits wide */
    memset(board_words, 0, sizeof board_words);
    memset(&c, 0, sizeof c);
    c.gen = 77;
    bc_zzring_init(&r, board, &g, NULL, NULL);
    r.wr = r.credit = c.consumed = c.last_wr = 0xFFFFFFFFUL - 2 * SRC_PERIOD + 1;   /* a multiple of 4 */
    r.at = (uint32_t)(r.wr % CAP);
    c.seen = 1;
    card_publish(&c);
    played_len = 0;
    stream(&r, &c, 50, 8 * SRC_PERIOD, &next);
    BC_CHECK(c.status == BC_ZZ_ST_OK && r.wr > 0xFFFFFFFFUL && played_len >= 40 * SRC_PERIOD);
    BC_CHECK(bc_zzring_poll(&r, &queued) == 0 && queued <= 9 * SRC_PERIOD && bc_zzring_room(&r) <= CAP / 4);
    BC_CHECK(rd(board + CTL_AT + 8) == 1);      /* the high word of the cursor went out */
}

/* the lease: a card scripted call by call */
typedef struct { int st; uint32_t contract; uint32_t gen; } step;
static const step *script;
static int script_n, script_at, acquires, releases;
static uint32_t asked_slot[8], asked_flags[8], released_gen[4];

static int fake_call(void *ctx, unsigned op, const uint8_t payload[48], uint8_t result[48])
{
    (void)ctx;
    if (op == BC_ZZ_OP_RING_RELEASE) {
        if (releases < 4) released_gen[releases] = (uint32_t)payload[4] << 24 | payload[5] << 16 | payload[6] << 8 | payload[7];
        releases++;
        return 0;
    }
    if (acquires < 8) { asked_slot[acquires] = payload[3]; asked_flags[acquires] = payload[15]; }
    acquires++;
    if (script_at >= script_n) return BC_ZZ_S_UNSUPPORTED;
    if (script[script_at].st == BC_ZZ_S_OK || script[script_at].st == BC_ZZ_S_BADREPLY) {
        grant_bytes(result, script[script_at].contract);
        result[3] = payload[3];                 /* the slot asked for */
        result[4] = 0; result[5] = 0; result[6] = 0; result[7] = (uint8_t)script[script_at].gen;
    }
    return script[script_at++].st;
}

static int lease(const step *sc, int n, bc_zzgrant *g, const char **why)
{
    script = sc; script_n = n; script_at = acquires = releases = 0;
    *why = "";
    return bc_zzring_lease(g, fake_call, NULL, BOARD, 44100, why);
}

static void lease_tests(void)
{
    bc_zzgrant g;
    const char *why;
    {   /* the plain case: big-endian, slot 1 */
        static const step sc[] = { { 0, BC_ZZ_CONTRACT_RATE_BE, 9 } };
        BC_CHECK(lease(sc, 1, &g, &why) == BC_ZZ_LEASE_OK && acquires == 1 && releases == 0 &&
                 asked_slot[0] == 1 && asked_flags[0] == 3 && g.generation == 9);
    }
    {   /* slot 1 taken, slot 2 free */
        static const step sc[] = { { BC_ZZ_S_BUSY, 0, 0 }, { 0, BC_ZZ_CONTRACT_RATE_BE, 5 } };
        BC_CHECK(lease(sc, 2, &g, &why) == BC_ZZ_LEASE_OK && asked_slot[1] == 2 && g.slot == 2);
    }
    {   /* older firmware: the big-endian flag is a bad request, little-endian works */
        static const step sc[] = { { BC_ZZ_S_BAD_REQUEST, 0, 0 }, { 0, BC_ZZ_CONTRACT_RATE_LE, 5 } };
        BC_CHECK(lease(sc, 2, &g, &why) == BC_ZZ_LEASE_OK && acquires == 2 && asked_flags[1] == 1 &&
                 asked_slot[1] == 1 && g.contract == BC_ZZ_CONTRACT_RATE_LE);
    }
    {   /* ... or "unsupported" for it: the same way on */
        static const step sc[] = { { BC_ZZ_S_UNSUPPORTED, 0, 0 }, { 0, BC_ZZ_CONTRACT_RATE_LE, 5 } };
        BC_CHECK(lease(sc, 2, &g, &why) == BC_ZZ_LEASE_OK && asked_flags[1] == 1);
    }
    {   /* a grant with the other byte order than asked: handed back, then
         * the little-endian request */
        static const step sc[] = { { 0, BC_ZZ_CONTRACT_RATE_LE, 7 }, { 0, BC_ZZ_CONTRACT_RATE_LE, 8 } };
        BC_CHECK(lease(sc, 2, &g, &why) == BC_ZZ_LEASE_OK && releases == 1 && released_gen[0] == 7 &&
                 g.generation == 8);
    }
    {   /* both byte orders give grants we cannot use: each handed back, none kept */
        static const step sc[] = { { 0, 99, 7 }, { 0, 99, 8 } };
        BC_CHECK(lease(sc, 2, &g, &why) == BC_ZZ_LEASE_NONE && releases == 2 && released_gen[1] == 8 &&
                 !strcmp(why, "ZZ9000AX: grant refused (format)"));
    }
    {   /* an answer that is not one: what can be handed back is, and that is that */
        static const step sc[] = { { BC_ZZ_S_BADREPLY, BC_ZZ_CONTRACT_RATE_BE, 7 } };
        BC_CHECK(lease(sc, 1, &g, &why) == BC_ZZ_LEASE_NONE && acquires == 1 && releases == 1 &&
                 released_gen[0] == 7);
    }
    {   /* everything taken (Zorro III: both slots; both byte orders asked) */
        static const step sc[] = { { BC_ZZ_S_BUSY, 0, 0 }, { BC_ZZ_S_BUSY, 0, 0 }, { BC_ZZ_S_BUSY, 0, 0 }, { BC_ZZ_S_BUSY, 0, 0 } };
        BC_CHECK(lease(sc, 4, &g, &why) == BC_ZZ_LEASE_BUSY && acquires == 4 && !strcmp(why, "ZZ9000AX in use"));
    }
    {   /* Zorro II: one slot, taken; slot 2 is a bad request */
        static const step sc[] = { { BC_ZZ_S_BUSY, 0, 0 }, { BC_ZZ_S_BAD_REQUEST, 0, 0 }, { BC_ZZ_S_BUSY, 0, 0 }, { BC_ZZ_S_BAD_REQUEST, 0, 0 } };
        BC_CHECK(lease(sc, 4, &g, &why) == BC_ZZ_LEASE_BUSY && releases == 0);
    }
    {   /* a card that does not answer is asked once */
        static const step sc[] = { { BC_ZZ_S_TIMEOUT, 0, 0 } };
        BC_CHECK(lease(sc, 1, &g, &why) == BC_ZZ_LEASE_NONE && acquires == 1 && !strcmp(why, "ZZ9000AX does not answer"));
    }
    {   /* a status nobody expects (a cancelled wait, an I/O error): the
         * request may have been granted, so no second one goes out */
        static const step sc[] = { { 8, 0, 0 }, { 0, BC_ZZ_CONTRACT_RATE_BE, 5 } };
        BC_CHECK(lease(sc, 2, &g, &why) == BC_ZZ_LEASE_NONE && acquires == 1 && !strcmp(why, "ZZ9000AX: card error"));
    }
    {   /* firmware without rate conversion */
        BC_CHECK(lease(NULL, 0, &g, &why) == BC_ZZ_LEASE_NONE && acquires == 2 && !strcmp(why, "ZZ9000AX firmware too old"));
    }
}

int main(void)
{
    grant_tests();
    run_stream(BC_ZZ_CONTRACT_RATE_BE);
    run_stream(BC_ZZ_CONTRACT_RATE_LE);
    lost_tests();
    stall_tests();
    lease_tests();
    return bc_test_done();
}

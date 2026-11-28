/* test_basics.c - the warm-up act: byte order, error texts, the ring, ALAC
 * framing and the title-bar glyph. If these wobble, nothing else stands. */
#include "bc_test.h"
#include "../src/core/bc_types.h"
#include "../src/core/bc_error.h"
#include "../src/audio/bc_ring.h"
#include "../src/audio/bc_alac.h"
#include "../src/cx/bc_glyph.c"     /* platform-free; built here for the test */

/* Independent reference: the sender's bit-by-bit encoder, transcribed. Slow
 * as a 7 MHz 68000 on purpose: it only has to be right. */
static size_t alac_ref(uint8_t *out, const int16_t *frames)
{
    size_t len = 0;
    unsigned cur = 0;
    int filled = 0, i;
    struct { unsigned long v; int bits; } hdr[6] = {
        {1, 3}, {0, 4}, {0, 12}, {0, 1}, {0, 2}, {1, 1}
    };
#define PUT(value, nbits) do { int b_; for (b_ = (nbits) - 1; b_ >= 0; --b_) { \
        cur = ((cur << 1) | (((unsigned long)(value) >> b_) & 1u)) & 0xFFu; \
        if (++filled == 8) { out[len++] = (uint8_t)cur; cur = 0; filled = 0; } } } while (0)
    for (i = 0; i < 6; i++)
        PUT(hdr[i].v, hdr[i].bits);
    for (i = 0; i < BC_ALAC_FRAMES * 2; i++)
        PUT((uint16_t)frames[i], 16);
    PUT(7, 3);
    if (filled > 0)
        out[len++] = (uint8_t)(cur << (8 - filled));
#undef PUT
    return len;
}

/* a tiny LCG (the classic 1103515245/12345 pair): reproducible noise */
static unsigned long seed = 12345;
static int16_t rnd16(void)
{
    seed = seed * 1103515245UL + 12345UL;
    return (int16_t)(seed >> 8);
}

static void test_bytes(void)
{
    uint8_t b[4];
    bc_put_be32(b, 0x11223344UL);
    BC_CHECK(b[0] == 0x11 && b[3] == 0x44);
    BC_CHECK(bc_get_be32(b) == 0x11223344UL);
    BC_CHECK(bc_get_le32(b) == 0x44332211UL);
    bc_put_le32(b, 0xA1B2C3D4UL);
    BC_CHECK(b[0] == 0xD4 && bc_get_le32(b) == 0xA1B2C3D4UL);
}

static void test_errors(void)
{
    BC_CHECK(strcmp(bc_error_text(BC_OK), "ok") == 0);
    BC_CHECK(strcmp(bc_error_text(BC_ERR_COUNT), "unknown error") == 0);
    BC_CHECK(bc_error_text(BC_ERR_CANCELLED)[0] != '\0');
}

/* fill to the brim, drain, wrap the storage, then wrap the 32-bit counters */
static void test_ring(void)
{
    static uint32_t store[8], in[10], out[10];
    bc_ring r;
    uint32_t i, n;

    for (i = 0; i < 10; i++)
        in[i] = 0x10000UL * i + i;
    bc_ring_init(&r, store, 8);
    BC_CHECK(bc_ring_fill(&r) == 0);
    BC_CHECK(bc_ring_write(&r, in, 10) == 8);        /* full at 8 */
    BC_CHECK(bc_ring_read(&r, out, 5) == 5);
    BC_CHECK_MEM(out, in, 5 * 4);
    n = bc_ring_write(&r, in + 8, 2);                 /* wraps */
    BC_CHECK(n == 2 && bc_ring_fill(&r) == 5);
    BC_CHECK(bc_ring_read(&r, out, 10) == 5);
    BC_CHECK(out[0] == in[5] && out[2] == in[7] && out[4] == in[9]);
    r.head = r.tail = 0xFFFFFFFEUL;                   /* counter wrap */
    BC_CHECK(bc_ring_write(&r, in, 4) == 4 && bc_ring_fill(&r) == 4);
}

/* the C packer and the fast packer against the reference, 20 rounds (one of
 * pure silence), plus the silence detector */
static void test_alac(void)
{
    static int16_t f[BC_ALAC_FRAMES * 2];
    static uint8_t a[BC_ALAC_MAX_BYTES + 8], b[BC_ALAC_MAX_BYTES + 8];
    size_t la, lb;
    int i, round, same = 1;

    for (round = 0; round < 20; round++) {
        for (i = 0; i < BC_ALAC_FRAMES * 2; i++)
            f[i] = round == 0 ? 0 : rnd16();
        la = bc_alac_pack_c(a, f);
        lb = alac_ref(b, f);
        if (la != lb || memcmp(a, b, la) != 0)
            same = 0;
        lb = bc_alac_pack_fast(b, f);
        if (la != lb || memcmp(a, b, la) != 0)
            same = 0;
    }
    BC_CHECK(same);
    BC_CHECK(la == 1412 && la <= BC_ALAC_MAX_BYTES);
    for (i = 0; i < BC_ALAC_FRAMES * 2; i++)
        f[i] = 0;
    bc_alac_pack_c(a, f);
    BC_CHECK(a[0] == 0x20 && a[1] == 0x00 && a[2] == 0x02);   /* 001 0000 ... 1 */
    BC_CHECK(bc_audio_is_silent(f, BC_ALAC_FRAMES));
    f[700] = 1;
    BC_CHECK(!bc_audio_is_silent(f, BC_ALAC_FRAMES));
}

/* The title-bar glyph stays inside its box at every bar height and state,
 * and lights the right waves. Not a single pixel spills over the border. */
typedef struct gbox { int x0, y0, w, h, out, ink[BC_INK_COUNT]; } gbox;
static void gfill(void *c, int x0, int y0, int x1, int y1, int ink)
{
    gbox *b = (gbox *)c;
    if (x0 < b->x0 || y0 < b->y0 || x1 >= b->x0 + b->w || y1 >= b->y0 + b->h || x1 < x0 || y1 < y0)
        b->out++;
    b->ink[ink] += (x1 - x0 + 1) * (y1 - y0 + 1);
}

static void test_glyph(void)
{
    int h, st, ax, bad = 0, lit_ok = 1;
    for (ax = 4; ax <= 16; ax += 4)
    for (h = 8; h <= 40; h++)
        for (st = -1; st <= 3; st++) {
            gbox b;
            memset(&b, 0, sizeof b);
            b.x0 = 3; b.y0 = 2; b.w = bc_glyph_width(h, ax); b.h = h;
            bc_glyph_ball(b.x0, b.y0, h, ax, st, gfill, &b);
            bad += b.out;
            if (st == 0 && b.ink[BC_INK_WAVE]) lit_ok = 0;
            if (st == 3 && b.ink[BC_INK_DIM]) lit_ok = 0;
            if (st == -1 && !b.ink[BC_INK_CROSS]) lit_ok = 0;
            if (!b.ink[BC_INK_BODY] || !b.ink[BC_INK_BALL_A] || !b.ink[BC_INK_BALL_B]) lit_ok = 0;
        }
    BC_CHECK(bad == 0);
    BC_CHECK(lit_ok);
    /* the hand-set badge: inside its box, waves lit by state, cross on error */
    bad = 0; lit_ok = 1;
    for (st = -1; st <= 3; st++) {
        gbox b;
        memset(&b, 0, sizeof b);
        b.x0 = 3; b.y0 = 2; b.w = BC_BADGE_W; b.h = BC_BADGE_H;
        bc_glyph_badge(b.x0, b.y0, st, gfill, &b);
        bad += b.out;
        if (st == 0 && b.ink[BC_INK_WAVE]) lit_ok = 0;
        if (st == 3 && b.ink[BC_INK_DIM]) lit_ok = 0;
        if (st >= 1 && !b.ink[BC_INK_WAVE]) lit_ok = 0;
        if (st == -1 && (!b.ink[BC_INK_CROSS] || b.ink[BC_INK_WAVE])) lit_ok = 0;
        if (!b.ink[BC_INK_BODY] || !b.ink[BC_INK_BALL_A] || !b.ink[BC_INK_BALL_B]) lit_ok = 0;
    }
    BC_CHECK(bad == 0);
    BC_CHECK(lit_ok);
}

int main(void)
{
    test_glyph();
    test_bytes();
    test_errors();
    test_ring();
    test_alac();
    return bc_test_done();
}

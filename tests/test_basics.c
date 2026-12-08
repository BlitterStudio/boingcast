/* test_basics.c - the warm-up act: byte order, error texts, the ring, ALAC
 * framing and the title-bar glyph. If these wobble, nothing else stands. */
#include "bc_test.h"
#include "../src/core/bc_types.h"
#include "../src/core/bc_error.h"
#include "../src/audio/bc_ring.h"
#include "../src/audio/bc_tone.h"
#include "../src/audio/bc_alac.h"
#include "../src/net/bc_mdns.h"
#include "../src/crypto/bc_md5.h"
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
    BC_CHECK(strcmp(bc_error_text(BC_ERR_SESSION_REFUSED), "the receiver turned down the session") == 0);
}

/* fill to the brim, drain, wrap the storage, then wrap the 32-bit counters */
/* a live source, fed in passes and read in packets, the passes now and then
 * late: with the cushion the late ones make no gap */
static void test_cushion(void)
{
    static uint32_t store[32768], buf[4410], out[352];
    static const int late[] = { 0, 15, 3, 18, 0, 7, 19, 1 };
    bc_ring r;
    int mode;
    uint32_t i;
    for (i = 0; i < 4410; i++) buf[i] = 1;
    for (mode = 0; mode < 2; mode++) {
        long ms, next = 0, pass = 0, owed = 0;
        unsigned long gaps = 0, full = 0;
        bc_bool fed = BC_FALSE;
        bc_ring_init(&r, store, 32768);
        r.cushion = mode ? BC_RING_CUSHION : 0;
        for (ms = 0; ms < 20000; ms++) {
            if (ms >= next) {                       /* 882 frames each 20 ms, late by 0..19 */
                bc_ring_write(&r, buf, 882);
                pass++;
                next = pass * 20 + late[pass % 8];
            }
            owed += 441;                            /* tenths of frames; packets every 20 ms */
            if (ms % 20 == 0)
                while (owed >= 3520) {
                    uint32_t got = bc_ring_take(&r, out, 352);
                    if (got < 352 && fed) gaps++;
                    if (got == 352) full++;
                    fed = got == 352;
                    owed -= 3520;
                }
        }
        if (mode) BC_CHECK(gaps == 0 && full > 2450);
        else BC_CHECK(gaps > 0);
    }
    /* the rest of a short sound comes too, when nothing follows it */
    bc_ring_init(&r, store, 32768);
    r.cushion = BC_RING_CUSHION;
    bc_ring_write(&r, buf, 500);
    for (i = 0; i < 100 && bc_ring_fill(&r); i++) bc_ring_take(&r, out, 352);
    BC_CHECK(bc_ring_fill(&r) == 0 && i > 30 && i < 40);
    /* dry: the cushion counts again */
    bc_ring_write(&r, buf, 1000);
    BC_CHECK(bc_ring_take(&r, out, 352) == 0);
    bc_ring_write(&r, buf, 4000);
    BC_CHECK(bc_ring_take(&r, out, 352) == 352);
}

/* bass and treble: off is bit-exact, boosts and cuts are what they say,
 * nothing wraps around at full scale */
static long tone_peak(int bass, int treble, long half, int amp)
{
    /* a square wave of 2 * half frames: for a first-order shelf its settled
     * plateau is the gain at low frequencies, its edge the one at high ones */
    static uint32_t f[4410];
    bc_tone t;
    long i, peak = 0;
    bc_tone_init(&t);
    bc_tone_set(&t, bass, treble);
    for (i = 0; i < 4410; i++) {
        int16_t v = (int16_t)((i / half) & 1 ? -amp : amp);
        f[i] = (uint32_t)(uint16_t)v << 16 | (uint16_t)v;
    }
    bc_tone_run(&t, f, 4410);
    for (i = 4410 - half * 2; i < 4410; i++) {
        long l = (int16_t)(f[i] >> 16), r = (int16_t)(f[i] & 0xFFFF);
        if (l != r) return -1;
        if (l < 0) l = -l;
        if (half > 100 ? i % half == half - 1 : l > peak) peak = l;
    }
    return peak;
}
static void test_tone(void)
{
    static uint32_t f[64], g[64];
    bc_tone t;
    uint32_t i;
    long lo, hi;
    for (i = 0; i < 64; i++) f[i] = g[i] = i * 2654435761UL;
    bc_tone_init(&t);
    bc_tone_run(&t, f, 64);
    BC_CHECK(memcmp(f, g, sizeof f) == 0);
    /* bass +6: the plateau (the low end) stays, 2 : 1 over the direct sound */
    lo = tone_peak(6, 0, 1000, 10000);
    hi = tone_peak(6, 0, 1, 10000);
    BC_CHECK(lo > 9900 && lo < 10100 && hi > 4900 && hi < 5400);
    /* treble -12: the fastest wave falls most, the plateau is untouched */
    lo = tone_peak(0, -12, 1000, 10000);
    hi = tone_peak(0, -12, 1, 10000);
    BC_CHECK(lo > 9900 && lo < 10100 && hi > 2500 && hi < 4200);
    /* every setting at full scale: no wrap-around */
    lo = 1;
    for (i = 0; i < 13 * 19; i++) if (tone_peak((int)(i % 13), (int)(i / 13) - 12, 1000, 32767) <= 8000) lo = 0;
    BC_CHECK(lo == 1);
    BC_CHECK(bc_tone_curve(6, 0, 0) >= 58 && bc_tone_curve(6, 0, 32) <= 3);
    BC_CHECK(bc_tone_curve(0, -6, 0) == 0 && bc_tone_curve(0, -6, 32) < -40);
}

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

/* one _airplay service the way the parser hands it over: SRV, TXT, A */
static void mdns_ap(bc_mdns_catalog *c, const char *inst, const char *label, const char *host,
                    uint16_t port, const char *txt, uint32_t ip)
{
    static bc_mdns_rr rr;
    uint8_t t[128];
    size_t n = 0;
    const char *p = txt;
    while (*p) {                                /* "a=1;b=2" -> length-prefixed strings */
        const char *e = strchr(p, ';');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        t[n++] = (uint8_t)l; memcpy(t + n, p, l); n += l;
        p += l + (e ? 1 : 0);
    }
    memset(&rr, 0, sizeof rr);
    strcpy(rr.name, inst); strcpy(rr.label0, label); rr.nlabels = 4;
    strcpy(rr.target, host); rr.port = port; rr.type = BC_MDNS_SRV;
    bc_mdns_catalog_add(c, &rr);
    rr.type = BC_MDNS_TXT; rr.txt = t; rr.txt_len = n;
    bc_mdns_catalog_add(c, &rr);
    memset(&rr, 0, sizeof rr);
    strcpy(rr.name, host); rr.type = BC_MDNS_A; rr.ipv4 = ip;
    bc_mdns_catalog_add(c, &rr);
}

/* Two different boxes, one name (an Apple TV and a HomeKit hub both called
 * after the room): both must stay, and a name must pick exactly one. The
 * same box seen twice still collapses into one entry. */
static void test_mdns_twins(void)
{
    static bc_mdns_catalog c;
    static bc_mdns_receiver r[8];
    int n, i, plain = -1, other = -1;
    bc_mdns_catalog_init(&c);
    mdns_ap(&c, "living room._airplay._tcp.local", "Living Room", "apple-tv.local", 7000,
            "deviceid=AA:BB:CC:00:00:01;model=AppleTV14,1;features=0x4A7FDFD5,0xBC177FDE", 0x0a000005);
    mdns_ap(&c, "living room (2)._airplay._tcp.local", "Living Room", "hub.local", 30404,
            "deviceid=AA:BB:CC:00:00:02;model=ExampleHub1,1;features=0x4A7FDFD5,0xBC177FDE", 0x0a000006);
    mdns_ap(&c, "kitchen._airplay._tcp.local", "Kitchen", "k1.local", 7000,
            "deviceid=AA:BB:CC:00:00:03;model=AudioAccessory5,1", 0x0a000007);
    mdns_ap(&c, "kitchen-old._airplay._tcp.local", "Kitchen", "k2.local", 7000,
            "deviceid=aabbcc000003;model=AudioAccessory5,1", 0);
    n = bc_mdns_receivers(&c, r, 8);
    BC_CHECK(n == 3);
    for (i = 0; i < n; i++) {
        if (!strcmp(r[i].name, "Living Room")) plain = i;
        if (strstr(r[i].name, "Living Room (")) other = i;
    }
    BC_CHECK(plain >= 0 && other >= 0);
    BC_CHECK(other >= 0 && strcmp(r[other].name, "Living Room (ExampleHub1,1)") == 0);
    BC_CHECK(plain >= 0 && other >= 0 && r[plain].ip != r[other].ip);
}

/* how many Cast entries a list holds */
static int count_cast(const bc_mdns_receiver *r, int n)
{
    int i, k = 0;
    for (i = 0; i < n; i++) if (r[i].auth == BC_AUTH_CAST) k++;
    return k;
}

/* one Google Cast device: instance, host, friendly name and id in the TXT */
static void mdns_cast(bc_mdns_catalog *c, int i, const char *fn, uint32_t ip)
{
    char inst[96], label[48], host[48], txt[96];
    sprintf(label, "Chromecast-%02d", i);
    sprintf(inst, "chromecast-%02d._googlecast._tcp.local", i);
    sprintf(host, "cc%02d.local", i);
    sprintf(txt, "id=0123456789abcdef00000000000000%02d;md=Chromecast;fn=%s", i, fn);
    mdns_ap(c, inst, label, host, 8009, txt, ip);
}

/* one RAOP service "AABBCCDDEExx@name" on its own host */
static void mdns_raop(bc_mdns_catalog *c, int i, const char *name, uint32_t ip)
{
    char inst[128], label[64], host[48];
    sprintf(label, "AABBCCDDEE%02X@%s", i, name);
    sprintf(inst, "aabbccddee%02x@%s._raop._tcp.local", i, name);
    sprintf(host, "speaker-%02d.local", i);
    mdns_ap(c, inst, label, host, 7000, "am=Speaker1,1;ft=0x5A7FFFF7,0x1E", ip);
}

/* max limits the merged list, not the raw records: twenty RAOP services
 * must not crowd out the Cast devices that come after them, and records of
 * one box seen twice count once. */
static void test_mdns_limit(void)
{
    static bc_mdns_catalog c;
    static bc_mdns_receiver r[16];
    char name[32];
    int n, i;
    bc_mdns_catalog_init(&c);
    for (i = 0; i < 20; i++) {
        sprintf(name, "Speaker %02d", i);
        mdns_raop(&c, i, name, 0x0a000100UL + (uint32_t)i);
    }
    for (i = 0; i < 4; i++) {
        sprintf(name, "TV %02d", i);
        mdns_cast(&c, i, name, 0x0a000200UL + (uint32_t)i);
    }
    n = bc_mdns_receivers(&c, r, 16);
    BC_CHECK(n == 16);
    BC_CHECK(count_cast(r, n) == 4);                /* all of them: fewer than half */
    for (i = 4; i < 12; i++) {
        sprintf(name, "TV %02d", i);
        mdns_cast(&c, i, name, 0x0a000200UL + (uint32_t)i);
    }
    n = bc_mdns_receivers(&c, r, 16);
    BC_CHECK(n == 16);
    BC_CHECK(count_cast(r, n) == 8);                /* half the list */
    for (i = 1; i < n; i++)                         /* still sorted */
        if (strcmp(r[i - 1].name, r[i].name) > 0) break;
    BC_CHECK(i == n);

    /* ten boxes, each announced twice (a stale instance on another host,
     * the same id, only the stale one with an address so far): ten
     * entries, and room for the TVs */
    bc_mdns_catalog_init(&c);
    for (i = 0; i < 10; i++) {
        char inst[64], host[32], txt[64];
        sprintf(name, "Speaker %02d", i);
        sprintf(txt, "deviceid=AA:BB:CC:00:01:%02d;model=Speaker1,1", i);
        sprintf(inst, "speaker-%02d._airplay._tcp.local", i);
        sprintf(host, "sp%02d.local", i);
        mdns_ap(&c, inst, name, host, 7000, txt, 0);
        sprintf(inst, "speaker-%02d-old._airplay._tcp.local", i);
        sprintf(host, "sp%02d-old.local", i);
        mdns_ap(&c, inst, name, host, 7000, txt, 0x0a000100UL + (uint32_t)i);
    }
    for (i = 0; i < 4; i++) {
        sprintf(name, "TV %02d", i);
        mdns_cast(&c, i, name, 0x0a000200UL + (uint32_t)i);
    }
    n = bc_mdns_receivers(&c, r, 16);
    BC_CHECK(n == 14);
    BC_CHECK(count_cast(r, n) == 4);
    BC_CHECK(r[0].ip != 0);                         /* the record with the address won */
}

/* Same name, no ids: two hosts with two addresses are two boxes (both
 * stay, with names that tell them apart); two hosts with one address are
 * one box under a renamed host (one entry). */
static void test_mdns_same_name(void)
{
    static bc_mdns_catalog c;
    static bc_mdns_receiver r[8];
    int n;
    bc_mdns_catalog_init(&c);
    mdns_ap(&c, "office._airplay._tcp.local", "Office", "box-a.local", 7000, "model=Bridge1,1", 0x0a000011);
    mdns_ap(&c, "office (2)._airplay._tcp.local", "Office", "box-b.local", 7000, "model=Bridge1,1", 0x0a000012);
    mdns_ap(&c, "den._airplay._tcp.local", "Den", "den.local", 7000, "model=Bridge1,1", 0x0a000013);
    mdns_ap(&c, "den-old._airplay._tcp.local", "Den", "den-2.local", 7000, "model=Bridge1,1", 0x0a000013);
    n = bc_mdns_receivers(&c, r, 8);
    BC_CHECK(n == 3);
    BC_CHECK(n == 3 && !strcmp(r[0].name, "Den"));
    BC_CHECK(n == 3 && !strcmp(r[1].name, "Office") && !strcmp(r[2].name, "Office (2)"));
    BC_CHECK(n == 3 && r[1].ip != r[2].ip);

    /* two Cast devices called the same, ids differ: both stay */
    bc_mdns_catalog_init(&c);
    mdns_cast(&c, 1, "Kitchen", 0x0a000021);
    mdns_cast(&c, 2, "Kitchen", 0x0a000022);
    n = bc_mdns_receivers(&c, r, 8);
    BC_CHECK(n == 2);
    BC_CHECK(n == 2 && !strcmp(r[0].name, "Kitchen") && !strcmp(r[1].name, "Kitchen (2)"));
}

/* Names come in UTF-8, the Amiga shows Latin-1. */
static void test_mdns_latin1(void)
{
    static bc_mdns_catalog c;
    static bc_mdns_receiver r[4];
    char s[64];
    int n;
    strcpy(s, "K\xC3\xBC" "che");                   /* U+00FC */
    bc_mdns_utf8_to_latin1(s);
    BC_CHECK(!strcmp(s, "K\xFC" "che"));
    bc_mdns_utf8_to_latin1(s);                      /* Latin-1 passes unchanged */
    BC_CHECK(!strcmp(s, "K\xFC" "che"));
    strcpy(s, "Anna\xE2\x80\x99s TV \xE2\x80\x93 1");  /* U+2019, U+2013 */
    bc_mdns_utf8_to_latin1(s);
    BC_CHECK(!strcmp(s, "Anna's TV - 1"));
    strcpy(s, "\xF0\x9F\x8E\xB5 \xE2\x82\xAC \xC2\xA9");  /* U+1F3B5, U+20AC, U+00A9 */
    bc_mdns_utf8_to_latin1(s);
    BC_CHECK(!strcmp(s, "? ? \xA9"));
    strcpy(s, "a\xC2\x85" "b\x80" "c\xE2\x82");     /* C1 control, stray byte, cut off */
    bc_mdns_utf8_to_latin1(s);
    BC_CHECK(!strcmp(s, "a?b?c?"));
    strcpy(s, "\xC0\xAF" "x\xE0\x80\xAF");          /* overlong forms */
    bc_mdns_utf8_to_latin1(s);
    BC_CHECK(!strcmp(s, "\xC0\xAF" "x?"));

    bc_mdns_catalog_init(&c);
    c.latin1 = BC_TRUE;
    mdns_ap(&c, "k\xc3\xbc" "che._airplay._tcp.local", "K\xC3\xBC" "che", "k.local", 7000,
            "model=Caf\xC3\xA9" "1,1", 0x0a000031);
    n = bc_mdns_receivers(&c, r, 4);
    BC_CHECK(n == 1 && !strcmp(r[0].name, "K\xFC" "che"));
    BC_CHECK(n == 1 && !strcmp(r[0].model, "Caf\xE9" "1,1"));
    c.latin1 = BC_FALSE;                            /* left as it came */
    n = bc_mdns_receivers(&c, r, 4);
    BC_CHECK(n == 1 && !strcmp(r[0].name, "K\xC3\xBC" "che"));
}

/* hex digits into an array inside a struct, with something on either side:
 * the shape a compiler once got wrong (see bc_hex) */
static void test_hex(void)
{
    struct { uint32_t before; char text[17]; uint8_t after[3]; } s;
    static const uint8_t in[8] = { 0xd4, 0x36, 0x98, 0xfa, 0x5c, 0xbe, 0x20, 0x82 };
    char md[33];
    memset(&s, 0x55, sizeof s);
    bc_hex(s.text, in, sizeof in);
    BC_CHECK(!strcmp(s.text, "d43698fa5cbe2082"));
    BC_CHECK(s.before == 0x55555555UL && s.after[0] == 0x55);
    bc_hex(s.text, in, 0);
    BC_CHECK(s.text[0] == 0 && s.text[1] == '4');
    bc_md5_hex("", md);
    BC_CHECK(!strcmp(md, "d41d8cd98f00b204e9800998ecf8427e"));
    bc_md5_hex("abc", md);
    BC_CHECK(!strcmp(md, "900150983cd24fb0d6963f7d28e17f72"));
}

int main(void)
{
    test_hex();
    test_mdns_twins();
    test_mdns_limit();
    test_mdns_same_name();
    test_mdns_latin1();
    test_glyph();
    test_bytes();
    test_errors();
    test_ring();
    test_cushion();
    test_tone();
    test_alac();
    return bc_test_done();
}

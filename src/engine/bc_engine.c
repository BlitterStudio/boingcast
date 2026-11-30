/* bc_engine.c - streaming session, audio feed and receiver lookup: the
 * conductor between the sender, the frame ring and whoever wants sound out
 * of the box. It keeps the ring topped up from a WAV, remembers pairing
 * credentials per address, and watches the clock so a link that cannot keep
 * real time gets a clear verdict instead of a slow death. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bc_engine.h"
#include "../audio/bc_wav.h"
#include "../audio/bc_tone.h"
#include "../core/bc_title.h"

#define RING_FRAMES (1UL << 17)     /* about 3 s, power of two as the ring likes it */
#define AHEAD_FRAMES 44100UL        /* keep 1 s queued from a WAV */
/* The too-slow detector: checked once a second over the last WATCH_S seconds. The stream
 * is given up when the sender is more than LAG_MAX frames behind the clock
 * and the lag grew by more than GROW_MIN frames a second (under ~97 % of
 * real time). Short stalls (a disk access, a busy moment) catch up. */
#define WATCH_S      4
#define LAG_MAX      44100UL        /* 1 s */
#define GROW_MIN     1323UL         /* 3 % of 44100 */
#define PKT_BYTES    1448UL         /* one encrypted ALAC packet on the wire */

struct bc_engine {
    bc_host *h;
    const bc_env *env;
    bc_engine_events ev;
    bc_sender *s;
    void *smem;
    bc_ring ring;
    bc_tone tone;
    uint32_t *ring_store;
    uint32_t chunk[4096];
    bc_engine_state state;
    bc_bool launched, wav_open, wav_done, used_creds, held;
    unsigned long fail_base;
    bc_wav wav;
    uint64_t drain_until;
    uint64_t watch_at;
    unsigned long lag[WATCH_S + 1];
    int lag_n;
    int volume;
    char name[64], key[40], file[40];
    bc_bool airplay2, cast;
    uint8_t creds[BC_CREDS_MAX];
    char title[BC_TITLE_MAX], wav_title[BC_TITLE_MAX];
    bc_bool no_title;
};

/* Change state and tell the owner, but only on an actual change. */
static void set_state(bc_engine *e, bc_engine_state st)
{
    if (e->state == st) return;
    e->state = st;
    if (e->ev.state) e->ev.state(e->ev.ctx, st);
}

/* ---- sender callbacks: translate sender events into engine states and
 * pass them on to the owner */
static void ev_launched(void *c, bc_bool ok)
{
    bc_engine *e = (bc_engine *)c;
    /* what an AHI program played while we connected is old news: without
     * this the whole session would run that much late, and a ring left full
     * drops frames on every late pass */
    if (ok) { bc_ring_skip(&e->ring, 0xFFFFFFFFUL); bc_ring_rest(&e->ring); }
    e->launched = ok;
    set_state(e, ok ? BC_ENG_STREAMING : BC_ENG_FAILED);
}
static void ev_closed(void *c)
{
    bc_engine *e = (bc_engine *)c;
    e->launched = BC_FALSE;
    if (e->state != BC_ENG_FAILED) set_state(e, BC_ENG_IDLE);
}
static void ev_pin(void *c)
{
    bc_engine *e = (bc_engine *)c;
    set_state(e, BC_ENG_WAIT_PIN);
    if (e->ev.pin_wanted) e->ev.pin_wanted(e->ev.ctx);
}
static void ev_progress(void *c, int pct)
{
    bc_engine *e = (bc_engine *)c;
    set_state(e, BC_ENG_PAIRING);
    if (e->ev.progress) e->ev.progress(e->ev.ctx, pct);
}
static void ev_failed(void *c, bc_error er, const char *d)
{
    bc_engine *e = (bc_engine *)c;
    /* stored credentials the receiver rejects (reset, or another device at
     * this address now): forget them, so the next connect pairs afresh */
    if (e->used_creds && d && !strncmp(d, "pair-verify", 11))
        e->env->store_put(e->env->ctx, e->key, (const uint8_t *)"", 0);
    set_state(e, BC_ENG_FAILED);
    if (e->ev.failed) e->ev.failed(e->ev.ctx, er, d);
}
static void ev_creds(void *c, const uint8_t *b, size_t n)
{
    bc_engine *e = (bc_engine *)c;
    e->env->store_put(e->env->ctx, e->key, b, n);
}

/* Allocate the engine, its ~3 s ring and the sender, wire up the callbacks
 * and offer the ring to the AHI driver. NULL when memory runs out. */
bc_engine *bc_engine_open(bc_host *h, const bc_engine_events *ev)
{
    const bc_env *env = bc_host_env(h);
    bc_engine *e = (bc_engine *)env->alloc(env->ctx, sizeof *e);
    bc_sender_events se;
    if (!e) return NULL;
    e->h = h;
    e->env = env;
    if (ev) e->ev = *ev;
    e->ring_store = (uint32_t *)env->alloc(env->ctx, RING_FRAMES * 4);
    e->smem = env->alloc(env->ctx, bc_sender_size());
    if (!e->ring_store || !e->smem) {
        bc_engine_close(e);
        return NULL;
    }
    se.ctx = e;
    se.launched = ev_launched;
    se.closed = ev_closed;
    se.pin_wanted = ev_pin;
    se.progress = ev_progress;
    se.failed = ev_failed;
    se.credentials = ev_creds;
    e->s = bc_sender_init(e->smem, bc_host_io(h), env, &se, bc_host_kernels(h));
    bc_ring_init(&e->ring, e->ring_store, RING_FRAMES);
    e->ring.cushion = BC_RING_CUSHION;
    bc_sender_attach_ring(e->s, &e->ring);
    bc_tone_init(&e->tone);
    bc_sender_attach_tone(e->s, &e->tone);
    bc_host_publish_ring(h, &e->ring);      /* the AHI driver may feed it */
#ifdef BC_AMIGA
    /* Fewer wake-ups, same rate: 2.5 packets per 20 ms tick on average. At
     * most 8 per tick (3x the rate) to catch up after a stall; bigger bursts
     * flooded the stack on a slow link (#64). */
    bc_sender_set_pacing(e->s, 20000UL, 8);
#endif
    e->volume = -1;
    bc_host_attach(h, e->s);
    return e;
}

/* Withdraw the ring from the driver first, then stop and free it all. */
void bc_engine_close(bc_engine *e)
{
    const bc_env *env;
    if (!e) return;
    env = e->env;
    if (e->s) {
        bc_host_publish_ring(e->h, NULL);
        bc_engine_stop(e);
        bc_host_attach(e->h, NULL);
    }
    if (e->wav_open) bc_wav_close(&e->wav);
    env->free(env->ctx, e->smem);
    env->free(env->ctx, e->ring_store);
    env->free(env->ctx, e);
}

/* The title for the TV: the WAV being played, else what the owner set. */
static void push_title(bc_engine *e)
{
    bc_sender_set_cast_title(e->s, e->no_title ? "" : e->wav_open ? e->wav_title : e->title);
}

void bc_engine_set_title(bc_engine *e, const char *title)
{
    e->no_title = title == NULL;
    bc_title_clean(e->title, sizeof e->title, title ? title : "");
    push_title(e);
}

/* Start a session: look up stored credentials under "creds-a.b.c.d", reset
 * the per-session counters and the rate watch, then kick off the sender. */
int bc_engine_connect(bc_engine *e, const bc_receiver *r0)
{
    bc_receiver r = *r0;
    long cl;
    sprintf(e->key, "creds-%lu.%lu.%lu.%lu", (unsigned long)(r.addr >> 24),
            (unsigned long)((r.addr >> 16) & 255), (unsigned long)((r.addr >> 8) & 255),
            (unsigned long)(r.addr & 255));
    strncpy(e->name, r.name ? r.name : "receiver", sizeof e->name - 1);
    e->name[sizeof e->name - 1] = 0;
    e->airplay2 = r.airplay2;
    e->cast = r.auth == BC_AUTH_CAST;
    cl = e->env->store_get(e->env->ctx, e->key, e->creds, sizeof e->creds);
    if (cl > 0 && r.auth == BC_AUTH_TRANSIENT && !r.creds)
        r.auth = BC_AUTH_PIN;          /* paired before: an Apple TV, verify only */
    if (cl > 0 && !r.creds) { r.creds = e->creds; r.creds_len = (size_t)cl; }
    e->launched = BC_FALSE;
    e->drain_until = 0;
    e->fail_base = bc_host_udp_failed(e->h);
    e->watch_at = 0;
    e->lag_n = 0;
    bc_ring_rest(&e->ring);
    e->used_creds = cl > 0;
    push_title(e);
    set_state(e, BC_ENG_CONNECTING);
    bc_sender_start(e->s, &r);
    /* after start (which forgets a pending volume): the stream begins at the
     * user's volume instead of the receiver's full one */
    if (e->volume >= 0) bc_sender_set_volume(e->s, e->volume);
    return 0;
}

void bc_engine_stop(bc_engine *e)
{
    int i;
    if (bc_sender_state(e->s) == BC_ST_IDLE) { set_state(e, BC_ENG_IDLE); return; }
    bc_sender_stop(e->s);
    for (i = 0; i < 10; i++)            /* 10 x 10 ms: let the TEARDOWN out */
        bc_host_poll(e->h, 10000);
    e->launched = BC_FALSE;
    set_state(e, BC_ENG_IDLE);
}

void bc_engine_submit_pin(bc_engine *e, const char *pin)
{
    set_state(e, BC_ENG_PAIRING);
    bc_sender_submit_pin(e->s, pin);
}

void bc_engine_set_volume(bc_engine *e, int pct)
{
    e->volume = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    bc_sender_set_volume(e->s, e->volume);
}

void bc_engine_set_tone(bc_engine *e, int bass, int treble) { bc_tone_set(&e->tone, bass, treble); }

int bc_engine_volume(const bc_engine *e) { return e->volume < 0 ? 100 : e->volume; }

/* Open a WAV as the audio source (44100 Hz only) and keep its base name
 * (after the last '/' or ':') for the status line. */
int bc_engine_play_wav(bc_engine *e, const char *path, const char **err)
{
    if (e->wav_open) { bc_wav_close(&e->wav); e->wav_open = BC_FALSE; }
    if (bc_wav_open(&e->wav, path, err)) return -1;
    if (e->wav.rate != 44100) {
        bc_wav_close(&e->wav);
        *err = "the file is not 44100 Hz";
        return -1;
    }
    {
        const char *b = path, *p;
        for (p = path; *p; p++) if (*p == '/' || *p == ':') b = p + 1;
        strncpy(e->file, b, sizeof e->file - 1);
        e->file[sizeof e->file - 1] = 0;
    }
    bc_title_from_path(e->wav_title, sizeof e->wav_title, path);
    e->wav_open = BC_TRUE;
    push_title(e);
    e->wav_done = BC_FALSE;
    e->drain_until = 0;
    return 0;
}

uint32_t bc_engine_write(bc_engine *e, const uint32_t *f, uint32_t n) { return bc_ring_write(&e->ring, f, n); }
uint32_t bc_engine_buffered(const bc_engine *e) { return bc_ring_fill(&e->ring); }
bc_bool bc_engine_wav_done(const bc_engine *e) { return e->wav_done; }
bc_engine_state bc_engine_state_of(const bc_engine *e) { return e->state; }
void bc_engine_stats(const bc_engine *e, unsigned long *p, unsigned long *r, unsigned long *u)
{
    bc_sender_stats(e->s, p, r, u);
}
unsigned long bc_engine_send_failures(const bc_engine *e) { return bc_host_udp_failed(e->h) - e->fail_base; }
const char *bc_engine_receiver_name(const bc_engine *e) { return e->name; }

/* Give up with BC_ERR_NET_TOO_SLOW when the stream can't keep real time,
 * and say how many KB/s made it versus how many the stream needs. */
static void watch_rate(bc_engine *e)
{
    uint64_t now = e->env->now_us(e->env->ctx);
    unsigned long lag, grow, got, kbs, need;
    char d[96];
    int i;
    if (!e->watch_at) { e->watch_at = now + 1000000UL; return; }
    if (now < e->watch_at) return;
    e->watch_at = now + 1000000UL;      /* one sample a second, also after a stall */
    lag = bc_sender_frames_behind(e->s);
    if (e->lag_n <= WATCH_S) e->lag[e->lag_n++] = lag;
    else {
        for (i = 0; i < WATCH_S; i++) e->lag[i] = e->lag[i + 1];
        e->lag[WATCH_S] = lag;
    }
    if (e->lag_n <= WATCH_S || lag <= LAG_MAX || lag <= e->lag[0]) return;
    /* falling behind in every second of the window: one stall that the
     * pacer is catching up from does not count */
    for (i = 0; i < WATCH_S; i++)
        if (e->lag[i + 1] <= e->lag[i]) return;
    grow = (lag - e->lag[0]) / WATCH_S;
    if (grow <= GROW_MIN) return;
    got = grow < 44100UL ? 44100UL - grow : 0;              /* frames a second that went out */
    kbs = got / 352UL * PKT_BYTES / 1000UL;
    need = 44100UL / 352UL * PKT_BYTES / 1000UL;
    sprintf(d, "Only %lu of %lu KB/s got through.", kbs, need);
    bc_sender_stop(e->s);
    for (i = 0; i < 10; i++)
        bc_host_poll(e->h, 10000);
    e->launched = BC_FALSE;
    ev_failed(e, BC_ERR_NET_TOO_SLOW, d);
}

/* One turn of the crank: sleep until the sender's next deadline (at most
 * max_us), keep the AHI driver out while a file plays, top the ring up to
 * 1 s ahead from the WAV, give the receiver 2.5 s to drain after the last
 * frame, watch the rate, tick the sender. */
int bc_engine_poll(bc_engine *e, long max_us)
{
    long dl = bc_sender_next_deadline_us(e->s);
    if (dl < 0 || dl > max_us) dl = max_us;
    if (bc_host_poll(e->h, dl)) return 1;
    if (e->wav_open != e->held) {       /* a file plays: the ring is ours alone */
        e->held = e->wav_open;
        bc_host_hold_ring(e->h, e->held);
    }
    if (e->launched && e->wav_open) {
        while (bc_ring_fill(&e->ring) < AHEAD_FRAMES && e->wav.frames_left) {
            uint32_t room = AHEAD_FRAMES - bc_ring_fill(&e->ring), n;
            if (room > 4096) room = 4096;
            n = bc_wav_read(&e->wav, e->chunk, room);
            if (!n) break;
            bc_ring_write(&e->ring, e->chunk, n);
        }
        if (!e->wav.frames_left && bc_ring_fill(&e->ring) == 0 && !e->wav_done) {
            uint64_t now = e->env->now_us(e->env->ctx);
            if (!e->drain_until)
                e->drain_until = now + 2500000UL;     /* the receiver's buffer */
            else if (now >= e->drain_until) {
                e->wav_done = BC_TRUE;
                bc_wav_close(&e->wav);
                e->wav_open = BC_FALSE;
            }
        }
    }
    if (e->launched) watch_rate(e);
    bc_sender_tick(e->s);
    return 0;
}

/* One line for STATUS and the GUI; while a WAV plays, mm:ss of what has
 * actually left the ring out of the total. */
void bc_engine_status(const bc_engine *e, char *out, size_t cap)
{
    static const char *names[] = { "idle", "connecting to", "pairing with", "waiting for the code of",
                                   "streaming to", "failed:" };
    char m[160];
    if (e->state == BC_ENG_IDLE)
        strcpy(m, "idle");
    else if (e->state == BC_ENG_STREAMING && e->wav_open && !e->wav_done) {
        uint32_t tot = e->wav.frames_total, played = tot - e->wav.frames_left;
        uint32_t q = bc_ring_fill(&e->ring);
        played = played > q ? played - q : 0;
        sprintf(m, "playing %.40s %lu:%02lu / %lu:%02lu to %.60s",
                e->file, (unsigned long)(played / 44100 / 60), (unsigned long)(played / 44100 % 60),
                (unsigned long)(tot / 44100 / 60), (unsigned long)(tot / 44100 % 60), e->name);
    } else
        sprintf(m, "%s %.60s%s", names[e->state], e->name,
                e->state == BC_ENG_STREAMING ? (e->cast ? " (Google Cast)" : e->airplay2 ? " (AirPlay 2)" : " (AirPlay 1)") : "");
    if (!cap) return;
    strncpy(out, m, cap - 1);
    out[cap - 1] = 0;
}

/* ------------------------------------------------------------ search */

#define SEARCH_MS 2000

struct bc_search {
    bc_host *h;
    bc_host_search hs;
    bc_mdns_catalog cat;                /* big: allocated only while searching */
};

/* A fresh catalog and an open socket; mdns_server is "host[:port]" (port
 * 5353 when left out) for stacks without multicast. */
bc_search *bc_search_start(bc_host *h, const char *mdns_server)
{
    const bc_env *env = bc_host_env(h);
    bc_search *s;
    uint32_t srv = 0;
    unsigned port = 5353;
    if (mdns_server) {
        char host[64];
        const char *c = strchr(mdns_server, ':');
        size_t l = c ? (size_t)(c - mdns_server) : strlen(mdns_server);
        if (l >= sizeof host) l = sizeof host - 1;
        memcpy(host, mdns_server, l);
        host[l] = 0;
        if (c) port = (unsigned)atoi(c + 1);
        if (bc_host_resolve(h, host, &srv)) return NULL;
    }
    s = (bc_search *)env->alloc(env->ctx, sizeof *s);
    if (!s) return NULL;
    s->h = h;
    bc_mdns_catalog_init(&s->cat);
    if (bc_host_search_start(h, &s->hs, SEARCH_MS, srv, (uint16_t)port, &s->cat)) {
        env->free(env->ctx, s);
        return NULL;
    }
    return s;
}

int bc_search_step(bc_search *s, long wait_ms) { return bc_host_search_step(s->h, &s->hs, wait_ms); }

int bc_search_result(const bc_search *s, bc_mdns_receiver *out, int max, char *how, size_t howcap)
{
    if (how && howcap) {
        strncpy(how, bc_host_search_how(&s->hs), howcap - 1);
        how[howcap - 1] = 0;
    }
    return bc_mdns_receivers(&s->cat, out, max);
}

void bc_search_end(bc_search *s)
{
    const bc_env *env;
    if (!s) return;
    env = bc_host_env(s->h);
    bc_host_search_stop(s->h, &s->hs);
    env->free(env->ctx, s);
}

int bc_browse(bc_host *h, const char *mdns_server, bc_mdns_receiver *out,
              int max, char *how, size_t howcap)
{
    bc_search *s = bc_search_start(h, mdns_server);
    int n;
    if (!s) return -1;
    while (bc_search_step(s, 100)) ;
    n = bc_search_result(s, out, max, how, howcap);
    bc_search_end(s);
    return n;
}

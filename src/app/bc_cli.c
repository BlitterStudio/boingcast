/* bc_cli.c - play a WAV file to one receiver. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bc_cli.h"
#include "bc_wav.h"
#include "../core/bc_error.h"
#include "../net/bc_mdns.h"

#define RING_FRAMES (1UL << 17)     /* about 3 s */
#define AHEAD_FRAMES 44100UL        /* keep 1 s queued */

typedef struct cli {
    bc_host *h;
    bc_sender *s;
    bc_bool launched, failed, closed, want_pin;
    bc_error err;
    char detail[200], store_key[40];
} cli;

static void ev_launched(void *c, bc_bool ok)
{
    cli *x = (cli *)c;
    if (ok) x->launched = BC_TRUE; else x->failed = BC_TRUE;
}
static void ev_closed(void *c) { ((cli *)c)->closed = BC_TRUE; }
static void ev_pin(void *c) { ((cli *)c)->want_pin = BC_TRUE; }
static void ev_progress(void *c, int pct)
{
    cli *x = (cli *)c;
    char m[48];
    if (pct % 10 == 0) {
        sprintf(m, "\rpairing... %d %%  ", pct);
        bc_host_print(x->h, m);
    }
}
static void ev_failed(void *c, bc_error e, const char *d)
{
    cli *x = (cli *)c;
    x->failed = BC_TRUE;
    x->err = e;
    strncpy(x->detail, d ? d : "", sizeof x->detail - 1);
}
static void ev_creds(void *c, const uint8_t *b, size_t n)
{
    cli *x = (cli *)c;
    const bc_env *env = bc_host_env(x->h);
    if (env->store_put(env->ctx, x->store_key, b, n))
        bc_host_print(x->h, "warning: could not store the pairing\n");
}

static const char *kind_of(const bc_mdns_receiver *r)
{
    switch (r->auth) {
    case BC_AUTH_PIN: return "AirPlay 2, on-screen code";
    case BC_AUTH_TRANSIENT: return "AirPlay 2";
    case BC_AUTH_PASSWORD: return "password";
    case BC_AUTH_LEGACY: return "old pairing (not supported)";
    case BC_AUTH_AUTHSETUP: return "AirPlay 1 (auth-setup)";
    default: return "AirPlay 1";
    }
}

static int browse(bc_host *h, const bc_cli_opts *o, bc_mdns_catalog *cat,
                  bc_mdns_receiver *rs, int max, char *how)
{
    uint32_t srv = 0;
    unsigned port = 5353;
    bc_mdns_catalog_init(cat);
    if (o->mdns_server) {
        char host[64];
        const char *c = strchr(o->mdns_server, ':');
        size_t l = c ? (size_t)(c - o->mdns_server) : strlen(o->mdns_server);
        if (l >= sizeof host) l = sizeof host - 1;
        memcpy(host, o->mdns_server, l);
        host[l] = 0;
        if (c) port = (unsigned)atoi(c + 1);
        if (bc_host_resolve(h, host, &srv)) return -1;
    }
    if (bc_host_mdns_browse(h, 2000, srv, (uint16_t)port, cat, how, 48) < 0)
        return -1;
    return bc_mdns_receivers(cat, rs, max);
}

static int list(bc_host *h, const bc_cli_opts *o)
{
    static bc_mdns_catalog cat;
    static bc_mdns_receiver rs[16];
    char how[48], line[400];
    int n = browse(h, o, &cat, rs, 16, how), i;
    if (n < 0) { bc_host_print(h, "cannot browse the network\n"); return 20; }
    for (i = 0; i < n; i++) {
        sprintf(line, "  %-20.40s %lu.%lu.%lu.%lu:%u  %-14.30s %s\n", rs[i].name,
                (unsigned long)(rs[i].ip >> 24), (unsigned long)((rs[i].ip >> 16) & 255),
                (unsigned long)((rs[i].ip >> 8) & 255), (unsigned long)(rs[i].ip & 255),
                (unsigned)bc_mdns_receiver_port(&rs[i]), rs[i].model, kind_of(&rs[i]));
        bc_host_print(h, line);
    }
    sprintf(line, "%d receiver%s (%s)\n", n, n == 1 ? "" : "s", how);
    bc_host_print(h, line);
    return 0;
}

static int ieq(const char *a, const char *b)
{
    while (*a && *b) {
        char x = *a++, y = *b++;
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return 0;
    }
    return *a == *b;
}

static bc_bool is_ip(const char *s)
{
    int dots = 0;
    for (; *s; s++) {
        if (*s == '.') dots++;
        else if (*s < '0' || *s > '9') return BC_FALSE;
    }
    return dots == 3;
}

int bc_cli_run(bc_host *h, const bc_cli_opts *o)
{
    const bc_env *env = bc_host_env(h);
    static uint32_t ring_store[RING_FRAMES], chunk[4096];
    static uint8_t creds[BC_CREDS_MAX];
    bc_sender_events ev;
    bc_receiver r;
    bc_ring ring;
    bc_wav wav;
    cli x;
    const char *err = NULL;
    void *mem;
    long cl;
    uint64_t drain_until = 0;
    int rc = 0;

    memset(&x, 0, sizeof x);
    x.h = h;
    if (o->list)
        return list(h, o);
    if (!o->receiver || !o->file) {
        bc_host_print(h, "a receiver and a WAV file are needed (or LIST)\n");
        return 20;
    }
    if (bc_wav_open(&wav, o->file, &err)) {
        fprintf(stderr, "%s: %s\n", o->file, err);
        return 20;
    }
    if (wav.rate != 44100) {
        fprintf(stderr, "%s: %lu Hz; AirPlay needs 44100 Hz\n", o->file, (unsigned long)wav.rate);
        bc_wav_close(&wav);
        return 20;
    }
    memset(&r, 0, sizeof r);
    r.port = (uint16_t)(o->port ? o->port : 7000);
    r.auth = o->auth;
    r.airplay2 = !o->airplay1;
    if (!is_ip(o->receiver)) {          /* a name: look it up by mDNS */
        static bc_mdns_catalog cat;
        static bc_mdns_receiver rs[16];
        char how[48];
        int n = browse(h, o, &cat, rs, 16, how), i;
        for (i = 0; i < n; i++)
            if (ieq(rs[i].name, o->receiver) && rs[i].ip) break;
        if (n < 0 || i == n) {
            if (bc_host_resolve(h, o->receiver, &r.addr)) {
                fprintf(stderr, "%s: no such receiver on the network\n", o->receiver);
                bc_wav_close(&wav);
                return 20;
            }
        } else {
            r.addr = rs[i].ip;
            if (!o->port) r.port = bc_mdns_receiver_port(&rs[i]);
            if (!o->auth_given) {
                r.auth = rs[i].auth;
                r.airplay2 = rs[i].airplay2 && rs[i].auth != BC_AUTH_PASSWORD;
            }
        }
    } else if (bc_host_resolve(h, o->receiver, &r.addr)) {
        fprintf(stderr, "%s: unknown receiver\n", o->receiver);
        bc_wav_close(&wav);
        return 20;
    }
    sprintf(x.store_key, "creds-%lu.%lu.%lu.%lu", (unsigned long)(r.addr >> 24),
            (unsigned long)((r.addr >> 16) & 255), (unsigned long)((r.addr >> 8) & 255),
            (unsigned long)(r.addr & 255));
    r.name = o->receiver;
    r.password = o->password;
    cl = env->store_get(env->ctx, x.store_key, creds, sizeof creds);
    if (cl > 0 && r.auth == BC_AUTH_TRANSIENT)
        r.auth = BC_AUTH_PIN;          /* paired before: an Apple TV, go straight to verify */
    if (cl > 0) { r.creds = creds; r.creds_len = (size_t)cl; }

    mem = env->alloc(env->ctx, bc_sender_size());
    if (!mem) {
        fprintf(stderr, "out of memory\n");
        bc_wav_close(&wav);
        return 20;
    }
    ev.ctx = &x;
    ev.launched = ev_launched;
    ev.closed = ev_closed;
    ev.pin_wanted = ev_pin;
    ev.progress = ev_progress;
    ev.failed = ev_failed;
    ev.credentials = ev_creds;
    x.s = bc_sender_init(mem, bc_host_io(h), env, &ev, bc_host_kernels(h));
    bc_ring_init(&ring, ring_store, RING_FRAMES);
    bc_sender_attach_ring(x.s, &ring);
    if (o->volume >= 0)
        bc_sender_set_volume(x.s, o->volume);
    bc_host_attach(h, x.s);
    bc_sender_start(x.s, &r);

    for (;;) {
        long dl = bc_sender_next_deadline_us(x.s);
        if (dl < 0 || dl > 10000) dl = 10000;
        if (bc_host_poll(h, dl)) {
            bc_host_print(h, "\nstopped\n");
            rc = 5;
            break;
        }
        if (x.want_pin) {
            char pin[16];
            x.want_pin = BC_FALSE;
            if (o->pin) {
                strncpy(pin, o->pin, sizeof pin - 1);
                pin[sizeof pin - 1] = 0;
            } else if (bc_host_read_line(h, "The receiver shows a code. Code: ", pin, sizeof pin) < 0) {
                rc = 5;
                break;
            }
            bc_sender_submit_pin(x.s, pin);
        }
        if (x.launched) {
            while (bc_ring_fill(&ring) < AHEAD_FRAMES && wav.frames_left) {
                uint32_t room = AHEAD_FRAMES - bc_ring_fill(&ring), n;
                if (room > 4096) room = 4096;
                n = bc_wav_read(&wav, chunk, room);
                if (!n) break;
                bc_ring_write(&ring, chunk, n);
            }
            if (!wav.frames_left && bc_ring_fill(&ring) == 0) {
                uint64_t now = env->now_us(env->ctx);
                if (!drain_until)
                    drain_until = now + 2500000UL;     /* the receiver's buffer */
                else if (now >= drain_until)
                    break;
            }
        }
        bc_sender_tick(x.s);
        if (x.failed || (x.closed && !x.failed)) {
            if (x.failed) {
                fprintf(stderr, "\n%s: %s\n", o->receiver, x.detail[0] ? x.detail : bc_error_text(x.err));
                rc = 20;
            } else {
                fprintf(stderr, "\n%s closed the connection\n", o->receiver);
                rc = 10;
            }
            break;
        }
    }
    bc_sender_stop(x.s);
    {   /* let the TEARDOWN out */
        int i;
        for (i = 0; i < 10; i++)
            bc_host_poll(h, 10000);
    }
    bc_host_attach(h, NULL);
    env->free(env->ctx, mem);
    bc_wav_close(&wav);
    return rc;
}

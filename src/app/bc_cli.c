/* bc_cli.c - play a WAV file to one receiver. */
#include <stdio.h>
#include <string.h>
#include "bc_cli.h"
#include "bc_wav.h"
#include "../core/bc_error.h"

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
    if (bc_host_resolve(h, o->receiver, &r.addr)) {
        fprintf(stderr, "%s: unknown receiver\n", o->receiver);
        bc_wav_close(&wav);
        return 20;
    }
    sprintf(x.store_key, "creds-%lu.%lu.%lu.%lu", (unsigned long)(r.addr >> 24),
            (unsigned long)((r.addr >> 16) & 255), (unsigned long)((r.addr >> 8) & 255),
            (unsigned long)(r.addr & 255));
    r.port = (uint16_t)(o->port ? o->port : 7000);
    r.auth = o->auth;
    r.airplay2 = !o->airplay1;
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

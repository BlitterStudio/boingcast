/* bc_cli.c - play a WAV file to one receiver. The no-frills Shell player:
 * parse nothing (main() did that), find the receiver, pair, stream, and
 * print a progress line now and then so the user knows the beam is still
 * running. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bc_cli.h"
#include "../audio/bc_wav.h"
#include "../engine/bc_engine.h"
#include "../core/bc_error.h"
#include "../net/bc_mdns.h"

/* Errors go to the same place as everything else: AmigaDOS has no way to
 * redirect stderr into a file, so a message on stderr is lost exactly when
 * a script needs it most. */
static void say(bc_host *h, const char *fmt, ...)
{
    char m[320];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    bc_host_print(h, m);
}




/* What LIST prints in the last column: the receiver's flavour of pairing. */
static const char *kind_of(const bc_mdns_receiver *r)
{
    switch (r->auth) {
    case BC_AUTH_PIN: return "AirPlay 2, on-screen code";
    case BC_AUTH_TRANSIENT: return "AirPlay 2";
    case BC_AUTH_PASSWORD: return "password";
    case BC_AUTH_LEGACY: return "old pairing (not supported)";
    case BC_AUTH_AUTHSETUP: return "AirPlay 1 (auth-setup)";
    case BC_AUTH_CAST: return "Google Cast";
    default: return "AirPlay 1";
    }
}

/* ASCII case-insensitive equality: "kitchen" finds "Kitchen". */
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

/* Digits and exactly three dots: good enough to tell a dotted quad from a
 * receiver name. */
static bc_bool is_ip(const char *s)
{
    int dots = 0;
    for (; *s; s++) {
        if (*s == '.') dots++;
        else if (*s < '0' || *s > '9') return BC_FALSE;
    }
    return dots == 3;
}

typedef struct cli {
    bc_host *h;
    bc_bool want_pin, failed;
    char detail[200];
    bc_error err;
} cli;

/* Engine callbacks: flag the PIN request, print pairing progress in 25 %
 * steps, remember why it failed. */
static void on_pin(void *c) { ((cli *)c)->want_pin = BC_TRUE; }
static void on_progress(void *c, int pct)
{
    char m[48];
    if (pct % 25 == 0) {
        sprintf(m, "\rpairing... %d %%  ", pct);
        bc_host_print(((cli *)c)->h, m);
    }
}
static void on_failed(void *c, bc_error e, const char *d)
{
    cli *x = (cli *)c;
    x->failed = BC_TRUE;
    x->err = e;
    strncpy(x->detail, d ? d : "", sizeof x->detail - 1);
}

/* LIST: browse, then one line per receiver (name, address:port, model,
 * kind) and a tally with how the browse got its answers. */
static int do_list(bc_host *h, bc_engine *eng, const bc_cli_opts *o)
{
    static bc_mdns_receiver rs[16];
    char how[48], line[400];
    int n = bc_engine_browse(eng, o->mdns_server, rs, 16, how, sizeof how), i;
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

/* The main act: open the engine, load the WAV, work out address, port and
 * pairing (mDNS beats defaults unless the user said otherwise), connect and
 * spin the poll loop in 10 ms slices until the WAV is done, the user stops
 * us, pairing fails or the receiver hangs up. */
int bc_cli_run(bc_host *h, const bc_cli_opts *o)
{
    bc_engine_events ev;
    bc_engine *eng;
    bc_receiver r;
    cli x;
    const char *err = NULL;
    int rc = 0;

    memset(&x, 0, sizeof x);
    x.h = h;
    memset(&ev, 0, sizeof ev);
    ev.ctx = &x;
    ev.pin_wanted = on_pin;
    ev.progress = on_progress;
    ev.failed = on_failed;
    eng = bc_engine_open(h, &ev);
    if (!eng) { bc_host_print(h, "out of memory\n"); return 20; }
    if (o->list) { rc = do_list(h, eng, o); bc_engine_close(eng); return rc; }
    if (!o->receiver || !o->file) {
        bc_host_print(h, "a receiver and a WAV file are needed (or LIST)\n");
        bc_engine_close(eng);
        return 20;
    }
    if (bc_engine_play_wav(eng, o->file, &err)) {
        say(h, "%s: %s\n", o->file, err);
        bc_engine_close(eng);
        return 20;
    }
    memset(&r, 0, sizeof r);
    r.port = (uint16_t)(o->port ? o->port : o->auth == BC_AUTH_CAST ? 8009 : 7000);
    r.auth = o->auth;
    r.airplay2 = !o->airplay1;
    r.name = o->receiver;
    r.password = o->password;
    if (!is_ip(o->receiver)) {          /* a name: look it up by mDNS */
        static bc_mdns_receiver rs[16];
        char how[48];
        int n = bc_engine_browse(eng, o->mdns_server, rs, 16, how, sizeof how), i;
        for (i = 0; i < n; i++)
            if (ieq(rs[i].name, o->receiver) && rs[i].ip) break;
        if (n < 0 || i == n) {
            if (bc_host_resolve(h, o->receiver, &r.addr)) {
                say(h, "%s: no such receiver on the network\n", o->receiver);
                bc_engine_close(eng);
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
        say(h, "%s: unknown receiver\n", o->receiver);
        bc_engine_close(eng);
        return 20;
    }
    if (o->volume >= 0)
        bc_engine_set_volume(eng, o->volume);
    bc_engine_connect(eng, &r);
    for (;;) {
        if (bc_engine_poll(eng, 10000)) { bc_host_print(h, "\nstopped\n"); rc = 5; break; }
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
            bc_engine_submit_pin(eng, pin);
        }
        if (bc_engine_wav_done(eng)) break;
        if (x.failed) {
            if (x.detail[0])
                say(h, "\n%s: %s (%s)\n", o->receiver, bc_error_text(x.err), x.detail);
            else
                say(h, "\n%s: %s\n", o->receiver, bc_error_text(x.err));
            rc = 20;
            break;
        }
        if (bc_engine_state_of(eng) == BC_ENG_IDLE) {
            say(h, "\n%s closed the connection\n", o->receiver);
            rc = 10;
            break;
        }
    }
    if (bc_engine_send_failures(eng)) {
        char m[96];
        sprintf(m, "\nwarning: %lu packets could not be sent (network too slow?)\n",
                bc_engine_send_failures(eng));
        bc_host_print(h, m);
    }
    bc_engine_close(eng);
    return rc;
}

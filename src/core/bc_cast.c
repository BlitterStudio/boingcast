/* bc_cast.c - Google Cast sender: CASTV2 over TLS, and the HTTP stream the
 * receiver pulls. See bc_cast.h.
 *
 * Two conversations at once: a polite protobuf-and-JSON chat on the
 * control channel (CONNECT, LAUNCH, LOAD, PING), and a firehose of raw
 * PCM on the HTTP side, paced to the microsecond clock so the receiver
 * never chokes and never starves. */
#include <stdio.h>
#include <string.h>
#include "bc_cast.h"
#include "bc_sender.h"
#include "bc_cast_art.h"
#include "bc_title.h"
#include "../crypto/bc_crypto_ref.h"

/* session states, in the order a good session walks through them */
enum { C_IDLE, C_CONNECTING, C_TLS, C_LAUNCHING, C_LOADING, C_STREAMING };

#define APP_ID      "CC1AD845"          /* Default Media Receiver */
#define NS_CONN     "urn:x-cast:com.google.cast.tp.connection"
#define NS_HEART    "urn:x-cast:com.google.cast.tp.heartbeat"
#define NS_RECV     "urn:x-cast:com.google.cast.receiver"
#define NS_MEDIA    "urn:x-cast:com.google.cast.media"
#define SENDER_ID   "sender-boingcast"

#define START_US    20000000UL          /* connect to playing: the whole show must start in 20 s */
#define PING_US     5000000UL
#define SILENT_US   15000000UL          /* nothing from the receiver: gone */
#define NOFETCH_US  12000000UL          /* nobody fetches the stream: gone */
#define PREROLL     11025UL             /* 250 ms sent at once when the stream starts */
#define QUEUE_MAX   (40UL * 1024)       /* bytes queued for the receiver before we hold back */
#define OWED_MAX    88200UL             /* 2 s the receiver did not take: dropped */

/* The WAV header says 0xFFFFFFFF bytes. A receiver that takes that as
 * the size would stop after 4 GiB (6 h 45 min): a little before, a new
 * LOAD makes it fetch the stream anew. */
#define RELOAD_BYTES 0xFC000000UL
#define HTTP_IDLE_US 10000000UL     /* 10 s for a request, or for a served one to go */
static uint64_t now(bc_cast *c) { return c->env->now_us(c->env->ctx); }

/* "Cast: " + a + b into the host log, each part capped at 90 characters */
static void logm(bc_cast *c, bc_log_level lv, const char *a, const char *b)
{
    char line[200];
    if (!c->env->log) return;
    sprintf(line, "Cast: %.90s%.90s", a, b ? b : "");
    c->env->log(c->env->ctx, lv, line);
}

/* ------------------------------------------------------------ framing
 * protobuf by hand: varints and length-delimited strings, nothing more */

/* base-128 varint, low 7 bits first, top bit = more to come */
static size_t put_varint(uint8_t *p, unsigned long v)
{
    size_t n = 0;
    while (v >= 0x80) { p[n++] = (uint8_t)(v | 0x80); v >>= 7; }
    p[n++] = (uint8_t)v;
    return n;
}

/* a length-delimited field: tag (field << 3 | 2), length, bytes */
static size_t put_str(uint8_t *p, int field, const char *s, size_t l)
{
    size_t n = put_varint(p, (unsigned long)(field << 3 | 2));
    n += put_varint(p + n, (unsigned long)l);
    memcpy(p + n, s, l);
    return n + l;
}

/* One CastMessage, framed: 4-byte big-endian length, then the six fields
 * (version, source, destination, namespace, payload type, JSON payload),
 * out through TLS. Too-big payloads are quietly not sent. */
static void send_msg(bc_cast *c, const char *ns, const char *dest, const char *json)
{
    static uint8_t m[2048];
    size_t n = 4, jl = strlen(json);
    if (jl > sizeof m - 256) return;
    m[n++] = 0x08; m[n++] = 0;                          /* protocol_version CASTV2_1_0 */
    n += put_str(m + n, 2, SENDER_ID, strlen(SENDER_ID));
    n += put_str(m + n, 3, dest, strlen(dest));
    n += put_str(m + n, 4, ns, strlen(ns));
    m[n++] = 0x28; m[n++] = 0;                          /* payload_type STRING */
    n += put_str(m + n, 6, json, jl);
    bc_put_be32(m, (uint32_t)(n - 4));
    bc_tls_write(&c->tls, m, n);
}

/* ------------------------------------------------------------ JSON bits
 * no parser, just a few well-aimed string searches: the receiver's JSON is
 * predictable enough for that */

/* "key":"value" from js[0..n), first occurrence; 0 when found */
static int jstr(const char *js, size_t n, const char *key, char *out, size_t cap)
{
    size_t kl = strlen(key), i;
    for (i = 0; i + kl + 2 < n; i++) {
        size_t j, o = 0;
        if (js[i] != '"' || memcmp(js + i + 1, key, kl) || js[i + 1 + kl] != '"') continue;
        j = i + kl + 2;
        while (j < n && (js[j] == ' ' || js[j] == ':')) j++;
        if (j >= n || js[j] != '"') continue;
        for (j++; j < n && js[j] != '"' && o + 1 < cap; j++) {
            if (js[j] == '\\' && j + 1 < n) j++;
            out[o++] = js[j];
        }
        out[o] = 0;
        return 0;
    }
    if (cap) out[0] = 0;
    return -1;
}

/* the JSON object around position at: [*a, *b) */
static int jobject(const char *js, size_t n, size_t at, size_t *a, size_t *b)
{
    size_t i = at;
    int depth = 0;
    bc_bool str = BC_FALSE;
    while (i > 0 && js[i] != '{') i--;
    if (js[i] != '{') return -1;
    *a = i;
    for (; i < n; i++) {
        char ch = js[i];
        if (str) { if (ch == '\\') i++; else if (ch == '"') str = BC_FALSE; continue; }
        if (ch == '"') str = BC_TRUE;
        else if (ch == '{') depth++;
        else if (ch == '}' && --depth == 0) { *b = i + 1; return 0; }
    }
    return -1;
}

/* memmem in miniature: first needle in js[0..n), or NULL */
static const char *jfind(const char *js, size_t n, const char *needle)
{
    size_t l = strlen(needle), i;
    for (i = 0; i + l <= n; i++)
        if (!memcmp(js + i, needle, l)) return js + i;
    return NULL;
}

/* ------------------------------------------------------------ session */

static void fail(bc_cast *c, bc_error e, const char *detail);

/* drop every HTTP client and stop listening */
static void http_close_all(bc_cast *c)
{
    int i;
    for (i = 0; i < 3; i++) {
        c->io->tcp_close(c->io->ctx, (bc_tcp)(BC_TCP_HTTP0 + i), BC_FALSE);
        memset(&c->http[i], 0, sizeof c->http[i]);
    }
    c->stream_slot = -1;
    if (c->http_port) c->io->tcp_unlisten(c->io->ctx);
    c->http_port = 0;
}

/* Curtain down: STOP the receiver app if a session runs, close TLS and
 * the control channel, close the HTTP side, back to idle. */
static void teardown(bc_cast *c)
{
    if (c->session[0] && bc_tls_ready(&c->tls)) {
        char j[160];
        sprintf(j, "{\"type\":\"STOP\",\"sessionId\":\"%.60s\",\"requestId\":%d}", c->session, ++c->req_id);
        send_msg(c, NS_RECV, "receiver-0", j);
    }
    bc_tls_close(&c->tls);
    c->io->tcp_close(c->io->ctx, BC_TCP_CONTROL, BC_TRUE);
    http_close_all(c);
    c->state = C_IDLE;
}

/* tear down and tell the sender: failed, then launched(FALSE) if it never
 * got to streaming, then closed */
static void fail(bc_cast *c, bc_error e, const char *detail)
{
    bc_bool starting = c->state != C_STREAMING;
    if (c->state == C_IDLE) return;
    logm(c, BC_LOG_WARN, "", detail);
    teardown(c);
    if (c->ev->failed) c->ev->failed(c->ev->ctx, e, detail);
    if (starting && c->ev->launched) c->ev->launched(c->ev->ctx, BC_FALSE);
    if (c->ev->closed) c->ev->closed(c->ev->ctx);
}

/* dotted quad from a host-order address */
static void ip_text(char *out, uint32_t a)
{
    sprintf(out, "%lu.%lu.%lu.%lu", (unsigned long)(a >> 24), (unsigned long)((a >> 16) & 255),
            (unsigned long)((a >> 8) & 255), (unsigned long)(a & 255));
}

/* LOAD: point the Default Media Receiver at our own stream.wav as a LIVE
 * audio/wav stream, with title, artist line and the cover art URL. The
 * title goes out here and only here: none of the documented media requests
 * changes the title of what is playing, and another LOAD would start the
 * stream over. */
static void send_load(bc_cast *c)
{
    char ip[20], j[1400], title[BC_TITLE_JSON_MAX];
    ip_text(ip, c->local_addr);
    bc_title_json(title, sizeof title, c->title[0] ? c->title : "BoingCast");
    sprintf(j,
        "{\"type\":\"LOAD\",\"requestId\":%d,\"autoplay\":true,\"currentTime\":0,"
        "\"media\":{\"contentId\":\"http://%s:%u/%s/stream.wav\",\"streamType\":\"LIVE\","
        "\"contentType\":\"audio/wav\",\"metadata\":{\"metadataType\":3,"
        "\"title\":\"%s\",\"artist\":\"Amiga is playing\",\"albumName\":\"BoingCast\","
        "\"images\":[{\"url\":\"http://%s:%u/%s/cover.png\",\"width\":720,\"height\":720}]}}}",
        ++c->req_id, ip, (unsigned)c->http_port, c->token, title, ip, (unsigned)c->http_port, c->token);
    send_msg(c, NS_MEDIA, c->transport, j);
    c->load_sent = BC_TRUE;
}

/* While launching: wait for our app to show up, take its transportId and
 * sessionId, CONNECT to it and send LOAD. Later: if our session vanishes
 * from the status, someone else has taken the screen. */
static void on_receiver_status(bc_cast *c, const char *js, size_t n)
{
    const char *app = jfind(js, n, "\"" APP_ID "\"");
    size_t a, b;
    if (c->state == C_LAUNCHING) {
        if (!app || jobject(js, n, (size_t)(app - js), &a, &b)) return;   /* not up yet */
        jstr(js + a, b - a, "transportId", c->transport, sizeof c->transport);
        jstr(js + a, b - a, "sessionId", c->session, sizeof c->session);
        if (!c->transport[0]) return;
        send_msg(c, NS_CONN, c->transport, "{\"type\":\"CONNECT\"}");
        c->state = C_LOADING;
        send_load(c);
        logm(c, BC_LOG_DEBUG, "receiver app up, LOAD sent", NULL);
        return;
    }
    if (c->state >= C_LOADING && c->session[0] && !jfind(js, n, c->session))
        fail(c, BC_ERR_CLOSED, "Stopped on the receiver");     /* another app took over */
}

/* PLAYING or BUFFERING after LOAD: we are on air. IDLE with a reason
 * afterwards: the show is over, with or without an ERROR. */
static void on_media_status(bc_cast *c, const char *js, size_t n)
{
    char st[24], why[24];
    jstr(js, n, "playerState", st, sizeof st);
    jstr(js, n, "idleReason", why, sizeof why);
    if (c->state == C_LOADING && (!strcmp(st, "PLAYING") || !strcmp(st, "BUFFERING"))) {
        c->state = C_STREAMING;
        c->launched_once = BC_TRUE;
        logm(c, BC_LOG_INFO, "streaming to ", c->name);
        if (c->ev->launched) c->ev->launched(c->ev->ctx, BC_TRUE);
        return;
    }
    if (!strcmp(st, "IDLE") && !strcmp(why, "INTERRUPTED") && c->reloaded_at &&
        now(c) - c->reloaded_at < 30000000UL)
        return;                         /* the old stream, replaced by our own LOAD */
    if (!strcmp(st, "IDLE") && why[0] && c->state >= C_LOADING) {
        if (!strcmp(why, "ERROR")) fail(c, BC_ERR_PROTOCOL, "The receiver could not play the stream");
        else fail(c, BC_ERR_CLOSED, "Stopped on the receiver");
    }
}

/* Decode one CastMessage just far enough: namespace (field 4) and the
 * JSON payload (field 6); varints are skipped, any other wire type ends
 * the walk. Then route by namespace and "type". Any message counts as a
 * sign of life. */
static void on_message(bc_cast *c, const uint8_t *m, size_t n)
{
    char ns[64], type[32];
    const char *pl = NULL;
    size_t pn = 0, off = 0;
    ns[0] = 0;
    while (off < n) {                   /* the six-field CastMessage */
        unsigned long tag = 0, v = 0;
        int sh = 0;
        while (off < n && sh < 32) { tag |= (unsigned long)(m[off] & 0x7F) << sh; sh += 7; if (!(m[off++] & 0x80)) break; }
        if ((tag & 7) == 0) {
            sh = 0;
            while (off < n && sh < 32) { if (!(m[off++] & 0x80)) break; sh += 7; }
        } else if ((tag & 7) == 2) {
            sh = 0;
            while (off < n && sh < 32) { v |= (unsigned long)(m[off] & 0x7F) << sh; sh += 7; if (!(m[off++] & 0x80)) break; }
            if (v > n - off) return;
            if ((tag >> 3) == 4 && v < sizeof ns) { memcpy(ns, m + off, v); ns[v] = 0; }
            if ((tag >> 3) == 6) { pl = (const char *)m + off; pn = v; }
            off += v;
        } else return;
    }
    if (!pl) return;
    c->heard_at = now(c);
    jstr(pl, pn, "type", type, sizeof type);
    if (!strcmp(ns, NS_HEART)) {
        if (!strcmp(type, "PING")) send_msg(c, NS_HEART, "receiver-0", "{\"type\":\"PONG\"}");
        return;
    }
    if (!strcmp(ns, NS_CONN) && !strcmp(type, "CLOSE")) {
        if (c->state >= C_LOADING) fail(c, BC_ERR_CLOSED, "Stopped on the receiver");
        return;
    }
    if (!strcmp(ns, NS_RECV)) {
        if (!strcmp(type, "RECEIVER_STATUS")) on_receiver_status(c, pl, pn);
        else if (!strcmp(type, "LAUNCH_ERROR")) fail(c, BC_ERR_PROTOCOL, "The receiver could not start its player");
        return;
    }
    if (!strcmp(ns, NS_MEDIA)) {
        if (!strcmp(type, "MEDIA_STATUS")) on_media_status(c, pl, pn);
        else if (!strcmp(type, "LOAD_FAILED") || !strcmp(type, "LOAD_CANCELLED") || !strcmp(type, "INVALID_REQUEST"))
            fail(c, BC_ERR_PROTOCOL, "The receiver refused the stream");
    }
}

/* decrypted CASTV2 bytes: 4-byte length, then the message */
static void tls_data(void *ctx, const uint8_t *d, size_t n)
{
    bc_cast *c = (bc_cast *)ctx;
    while (n && c->state != C_IDLE) {
        size_t take;
        if (c->skip) {                  /* a message too long to keep */
            take = n < c->skip ? n : c->skip;
            c->skip -= take; d += take; n -= take;
            continue;
        }
        if (c->rxlen < 4) {
            take = 4 - c->rxlen;
            if (take > n) take = n;
            memcpy(c->rx + c->rxlen, d, take);
            c->rxlen += take; d += take; n -= take;
            if (c->rxlen < 4) return;
            if (bc_get_be32(c->rx) > sizeof c->rx - 4) {
                c->skip = bc_get_be32(c->rx);
                c->rxlen = 0;
                continue;
            }
        }
        take = 4 + bc_get_be32(c->rx) - c->rxlen;
        if (take > n) take = n;
        memcpy(c->rx + c->rxlen, d, take);
        c->rxlen += take; d += take; n -= take;
        if (c->rxlen == 4 + bc_get_be32(c->rx)) {
            size_t l = c->rxlen - 4;
            c->rxlen = 0;
            on_message(c, c->rx + 4, l);
        }
    }
}

/* TLS records out to the control socket */
static void tls_send(void *ctx, const uint8_t *d, size_t n)
{
    bc_cast *c = (bc_cast *)ctx;
    c->io->tcp_send(c->io->ctx, BC_TCP_CONTROL, d, n);
}

/* ------------------------------------------------------------ HTTP
 * the world's smallest web server: three slots, two files, one 404 */

static void http_send(bc_cast *c, int slot, const char *s)
{
    c->io->tcp_send(c->io->ctx, (bc_tcp)(BC_TCP_HTTP0 + slot), (const uint8_t *)s, strlen(s));
}

/* Answer GET /stream.wav: headers, then a 44-byte WAV header with the
 * sizes set to 0xFFFFFFFF (endless), then the pacing clock starts with
 * PREROLL frames owed. HEAD gets the headers only. */
static void stream_begin(bc_cast *c, int slot, bc_bool head)
{
    static const uint8_t wav[44] = {
        'R','I','F','F', 0xFF,0xFF,0xFF,0xFF, 'W','A','V','E', 'f','m','t',' ', 16,0,0,0,
        1,0, 2,0, 0x44,0xAC,0,0, 0x10,0xB1,0x02,0, 4,0, 16,0, 'd','a','t','a', 0xFF,0xFF,0xFF,0xFF };
    http_send(c, slot, "HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nCache-Control: no-cache\r\n"
                       "Accept-Ranges: none\r\nConnection: close\r\nServer: BoingCast\r\n\r\n");
    if (head) { c->io->tcp_close(c->io->ctx, (bc_tcp)(BC_TCP_HTTP0 + slot), BC_TRUE); return; }
    if (c->stream_slot >= 0 && c->stream_slot != slot) {     /* a new fetch replaces the old one */
        c->io->tcp_close(c->io->ctx, (bc_tcp)(BC_TCP_HTTP0 + c->stream_slot), BC_FALSE);
        memset(&c->http[c->stream_slot], 0, sizeof c->http[0]);
    }
    c->io->tcp_send(c->io->ctx, (bc_tcp)(BC_TCP_HTTP0 + slot), wav, sizeof wav);
    c->http[slot].streaming = BC_TRUE;
    c->stream_slot = slot;
    c->ever_streamed = BC_TRUE;
    c->lost_at = 0;
    c->stream_bytes = sizeof wav;
    c->pace_at = now(c);
    c->pace_rem = 0;
    c->owed = PREROLL;
    logm(c, BC_LOG_DEBUG, "the receiver fetches the stream", NULL);
}

/* route a complete request: the stream, the cover, or a 404 */
static void http_request(bc_cast *c, int slot)
{
    bc_cast_http *h = &c->http[slot];
    bc_bool head = !strncmp(h->req, "HEAD ", 5);
    const char *path = strchr(h->req, ' ');
    char hd[160];
    if (!path) path = "";
    else path++;
    /* only what carries this session's random token: the server listens on
     * the whole LAN (a speaker group's leader may fetch from another address
     * than the one we talk to), so the URL itself is the key */
    if (path[0] == '/' && !strncmp(path + 1, c->token, 16) && path[17] == '/') path += 17;
    else path = "";
    if (!strncmp(path, "/stream.wav", 11)) { stream_begin(c, slot, head); return; }
    if (!strncmp(path, "/cover.png", 10)) {
        sprintf(hd, "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: %lu\r\n"
                    "Connection: close\r\nServer: BoingCast\r\n\r\n", (unsigned long)bc_cast_cover_len);
        http_send(c, slot, hd);
        if (!head) c->io->tcp_send(c->io->ctx, (bc_tcp)(BC_TCP_HTTP0 + slot), bc_cast_cover, bc_cast_cover_len);
    } else {
        http_send(c, slot, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    }
    c->io->tcp_close(c->io->ctx, (bc_tcp)(BC_TCP_HTTP0 + slot), BC_TRUE);
    memset(h, 0, sizeof *h);
}

/* collect the request until the blank line (or a full buffer) */
static void http_data(bc_cast *c, int slot, const uint8_t *d, size_t n)
{
    bc_cast_http *h = &c->http[slot];
    if (h->streaming) return;           /* the receiver says nothing more we need */
    if (h->rl + n >= sizeof h->req) n = sizeof h->req - 1 - h->rl;
    memcpy(h->req + h->rl, d, n);
    h->rl += n;
    h->req[h->rl] = 0;
    if (strstr(h->req, "\r\n\r\n") || h->rl == sizeof h->req - 1) http_request(c, slot);
}

/* ------------------------------------------------------------ the stream
 * the beam waits for no one, and neither does the receiver's buffer */

/* The pacer. Elapsed microseconds become frames owed (44100 / 1e6 =
 * 441 / 10000, the remainder carried so no frame is lost to rounding).
 * Owed frames go out in chunks while the socket queue has room; an empty
 * ring is padded with silence and counted as an underrun once per gap. */
static void stream_tick(bc_cast *c)
{
    uint64_t t = now(c);
    uint32_t d = (uint32_t)(t - c->pace_at);
    bc_tcp ch;
    if (c->stream_slot < 0) return;
    ch = (bc_tcp)(BC_TCP_HTTP0 + c->stream_slot);
    if (d > 1000000UL) d = 1000000UL;   /* after a long stall: no burst beyond a second */
    c->pace_at = t;
    c->pace_rem += d * 441UL;
    c->owed += c->pace_rem / 10000UL;
    c->pace_rem %= 10000UL;
    while (c->owed) {
        uint32_t want = c->owed < BC_CAST_CHUNK ? c->owed : BC_CAST_CHUNK, got = 0, i;
        uint8_t *o = c->out;
        if (c->io->tcp_queued(c->io->ctx, ch) + want * 4 > QUEUE_MAX) break;   /* the receiver is full */
        if (c->ring) got = bc_ring_take(c->ring, c->frames, want);
        if (got < want) {
            if (c->last_full && c->ring) c->underruns++;
            memset(c->frames + got, 0, (want - got) * 4);
        }
        c->last_full = got == want;
        if (c->tone) bc_tone_run(c->tone, c->frames, want);
        for (i = 0; i < want; i++) {    /* to LE 16 bit, times the gain (/ 32768) */
            uint32_t f = c->frames[i];
            long l = (long)(int16_t)(f >> 16), r = (long)(int16_t)f;
            if (c->gain != 32768UL) { l = l * (long)c->gain >> 15; r = r * (long)c->gain >> 15; }
            *o++ = (uint8_t)l; *o++ = (uint8_t)(l >> 8);
            *o++ = (uint8_t)r; *o++ = (uint8_t)(r >> 8);
        }
        c->io->tcp_send(c->io->ctx, ch, c->out, want * 4);
        c->owed -= want;
        c->frames_sent += want;
        c->stream_bytes += want * 4;
        c->chunks++;
    }
    if (c->stream_bytes > RELOAD_BYTES && (!c->reloaded_at || t - c->reloaded_at > 60000000UL)) {
        logm(c, BC_LOG_DEBUG, "4 GiB near: the stream starts anew", NULL);
        send_load(c);
        c->reloaded_at = t;
    }
    if (c->owed > OWED_MAX) {           /* not taken for 2 s: drop it, keep up with the clock */
        uint32_t drop = c->owed - OWED_MAX / 2;
        while (drop && c->ring && bc_ring_fill(c->ring)) {
            uint32_t k = drop < BC_CAST_CHUNK ? drop : BC_CAST_CHUNK;
            k = bc_ring_read(c->ring, c->frames, k);
            if (!k) break;
            drop -= k;
        }
        c->owed = OWED_MAX / 2;
    }
}

/* ------------------------------------------------------------ API
 * what bc_sender sees */

void bc_cast_init(bc_cast *c, const bc_io *io, const bc_env *env,
                  const struct bc_sender_events *ev, const bc_kernels *k)
{
    memset(c, 0, sizeof *c);
    c->io = io;
    c->env = env;
    c->ev = ev;
    c->k = k;
    c->stream_slot = -1;
    c->volume = 100;
    c->gain = 32768UL;
}

void bc_cast_attach_ring(bc_cast *c, bc_ring *ring) { c->ring = ring; }
void bc_cast_attach_tone(bc_cast *c, bc_tone *tone) { c->tone = tone; }

void bc_cast_set_title(bc_cast *c, const char *t)
{
    bc_title_clean(c->title, sizeof c->title, t ? t : "");
}

/* Fresh session: reset everything per-session, connect the control
 * channel (port 8009 unless told otherwise). */
void bc_cast_start(bc_cast *c, uint32_t addr, uint16_t port, const char *name)
{
    if (c->state != C_IDLE) teardown(c);
    c->addr = addr;
    c->port = port ? port : 8009;
    strncpy(c->name, name ? name : "receiver", sizeof c->name - 1);
    c->name[sizeof c->name - 1] = 0;
    c->transport[0] = c->session[0] = 0;
    c->rxlen = c->skip = 0;
    c->launched_once = c->load_sent = c->ever_streamed = BC_FALSE;
    c->frames_sent = c->chunks = c->underruns = 0;
    c->stream_bytes = c->reloaded_at = 0;
    c->owed = 0;
    c->last_full = BC_FALSE;
    c->stream_slot = -1;
    c->start_at = c->heard_at = now(c);
    c->lost_at = 0;
    c->state = C_CONNECTING;
    logm(c, BC_LOG_INFO, "connecting to ", c->name);
    c->io->tcp_connect(c->io->ctx, BC_TCP_CONTROL, addr, c->port);
}

void bc_cast_stop(bc_cast *c)
{
    if (c->state == C_IDLE) return;
    teardown(c);
    logm(c, BC_LOG_INFO, "session stopped", NULL);    /* no event: the owner asked for it */
}

void bc_cast_set_volume(bc_cast *c, int pct)
{
    c->volume = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    /* a gentle curve: half the slider is about a quarter of the level
     * (gain = volume^2, scaled so 100 gives 32768) */
    c->gain = (uint32_t)((unsigned long)c->volume * (unsigned long)c->volume * 32768UL / 10000UL);
}

int bc_cast_state(const bc_cast *c)
{
    return c->state == C_IDLE ? 0 : c->state == C_STREAMING ? 2 : 1;
}

void bc_cast_stats(const bc_cast *c, unsigned long *chunks, unsigned long *underruns)
{
    if (chunks) *chunks = c->chunks;
    if (underruns) *underruns = c->underruns;
}

unsigned long bc_cast_frames_behind(const bc_cast *c)
{
    return c->state == C_STREAMING && c->owed > 4410UL ? c->owed : 0;
}

long bc_cast_next_deadline_us(const bc_cast *c)
{
    if (c->state == C_IDLE) return -1;
    return c->stream_slot >= 0 ? 20000L : 100000L;
}

/* Control channel up: note our own address (the receiver needs it for
 * the stream URL), start TLS. An HTTP slot up: a fresh client. */
void bc_cast_on_tcp_connected(bc_cast *c, bc_tcp ch, const bc_endpoint *local)
{
    if (ch == BC_TCP_CONTROL) {
        uint8_t rnd[64];
        bc_tls_cb cb;
        if (c->state != C_CONNECTING) return;
        c->local_addr = local->addr;
        c->env->random(c->env->ctx, rnd, sizeof rnd);
        cb.ctx = c;
        cb.send = tls_send;
        cb.data = tls_data;
        c->state = C_TLS;
        bc_tls_start(&c->tls, c->k, &cb, rnd);
        memset(rnd, 0, sizeof rnd);
        return;
    }
    if (ch >= BC_TCP_HTTP0 && ch <= BC_TCP_HTTP2) {
        bc_cast_http *h = &c->http[ch - BC_TCP_HTTP0];
        memset(h, 0, sizeof *h);
        h->up = BC_TRUE;
        h->since = now(c);
    }
}

void bc_cast_on_tcp_failed(bc_cast *c, bc_tcp ch, const char *reason)
{
    if (ch == BC_TCP_CONTROL) fail(c, BC_ERR_CONNECT, reason ? reason : "connection failed");
}

/* Control bytes go through TLS; the moment the handshake completes we
 * open the HTTP port, CONNECT and LAUNCH the Default Media Receiver. HTTP
 * bytes go to their slot. */
void bc_cast_on_tcp_data(bc_cast *c, bc_tcp ch, const uint8_t *d, size_t n)
{
    if (c->state == C_IDLE) return;
    if (ch == BC_TCP_CONTROL) {
        bc_bool was = bc_tls_ready(&c->tls);
        if (bc_tls_feed(&c->tls, d, n)) {
            fail(c, BC_ERR_CRYPTO, c->tls.err);
            return;
        }
        if (!was && bc_tls_ready(&c->tls) && c->state == C_TLS) {
            char j[96];
            c->http_port = c->io->tcp_listen(c->io->ctx);
            if (!c->http_port) { fail(c, BC_ERR_CONNECT, "cannot open a port for the stream"); return; }
            {   /* a fresh token for the stream URLs of this session */
                static const char hx[] = "0123456789abcdef";
                uint8_t r[8];
                int i;
                c->env->random(c->env->ctx, r, sizeof r);
                for (i = 0; i < 8; i++) {
                    c->token[2 * i] = hx[r[i] >> 4];
                    c->token[2 * i + 1] = hx[r[i] & 15];
                }
                c->token[16] = 0;
                bc_wipe(r, sizeof r);
            }
            send_msg(c, NS_CONN, "receiver-0", "{\"type\":\"CONNECT\"}");
            sprintf(j, "{\"type\":\"LAUNCH\",\"appId\":\"" APP_ID "\",\"requestId\":%d}", ++c->req_id);
            send_msg(c, NS_RECV, "receiver-0", j);
            c->state = C_LAUNCHING;
            c->ping_at = now(c) + PING_US;
            logm(c, BC_LOG_DEBUG, "secure channel up, launching the player", NULL);
        }
        return;
    }
    if (ch >= BC_TCP_HTTP0 && ch <= BC_TCP_HTTP2) http_data(c, ch - BC_TCP_HTTP0, d, n);
}

/* Control gone: the session is over. The stream slot gone: start the
 * NOFETCH_US countdown, the receiver may come back for more. */
void bc_cast_on_tcp_closed(bc_cast *c, bc_tcp ch, const char *reason)
{
    if (c->state == C_IDLE) return;
    if (ch == BC_TCP_CONTROL) {
        if (c->state == C_STREAMING && !reason) fail(c, BC_ERR_CLOSED, "The receiver closed the connection");
        else fail(c, BC_ERR_CLOSED, reason ? reason : "The receiver closed the connection");
        return;
    }
    if (ch >= BC_TCP_HTTP0 && ch <= BC_TCP_HTTP2) {
        int s = ch - BC_TCP_HTTP0;
        if (s == c->stream_slot) {
            c->stream_slot = -1;
            c->lost_at = now(c);
            logm(c, BC_LOG_DEBUG, "the receiver stopped fetching the stream", NULL);
        }
        memset(&c->http[s], 0, sizeof c->http[s]);
    }
}

/* The heartbeat: start timeout, PING every 5 s, the silence watchdog,
 * the no-fetch watchdog, then feed the stream. */
void bc_cast_tick(bc_cast *c)
{
    uint64_t t;
    if (c->state == C_IDLE) return;
    t = now(c);
    if (c->state != C_STREAMING && t - c->start_at > START_US) {
        fail(c, BC_ERR_TIMEOUT, c->state <= C_TLS ? "Timed out waiting for the device" :
                                "The receiver did not start the stream");
        return;
    }
    if (c->state >= C_LAUNCHING) {
        if (t >= c->ping_at) {
            send_msg(c, NS_HEART, "receiver-0", "{\"type\":\"PING\"}");
            c->ping_at = t + PING_US;
        }
        if (t - c->heard_at > SILENT_US) {
            fail(c, BC_ERR_TIMEOUT, "The receiver stopped answering (switched off or asleep)");
            return;
        }
    }
    if (c->state == C_STREAMING && c->stream_slot < 0 &&
        ((c->lost_at && t - c->lost_at > NOFETCH_US) || (!c->ever_streamed && t - c->start_at > START_US))) {
        fail(c, BC_ERR_CLOSED, "The receiver stopped fetching the stream");
        return;
    }
    {   /* a client that connected and never finished a request (or one
         * served and left half-open by the other side) gives its slot back */
        int i;
        for (i = 0; i < 3; i++)
            if (c->http[i].up && !c->http[i].streaming && t - c->http[i].since > HTTP_IDLE_US) {
                c->io->tcp_close(c->io->ctx, (bc_tcp)(BC_TCP_HTTP0 + i), BC_FALSE);
                memset(&c->http[i], 0, sizeof c->http[i]);
            }
    }
    stream_tick(c);
}

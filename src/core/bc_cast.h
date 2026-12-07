/* bc_cast.h - Google Cast sender, sans-I/O, inside bc_sender.
 *
 * Adapted from FXChainPlayer's CastChannel and PcmStreamServer (same
 * author). Flow: TCP to port 8009, TLS (bc_tls), CASTV2 messages (a
 * six-field protobuf, hand-framed): CONNECT, LAUNCH the Default Media
 * Receiver, CONNECT to its transport, LOAD our stream URL. The receiver
 * then fetches http://<this Amiga>:<port>/stream.wav from a small HTTP
 * server here: an endless 44.1 kHz 16-bit stereo WAV, paced by the clock,
 * plus /cover.png for the picture on the TV. Heartbeat PING every 5 s.
 *
 * The other half of the party trick: the Amiga turns web server, and the
 * TV across the room is its most loyal client. */
#ifndef BC_CAST_H
#define BC_CAST_H

#include "bc_types.h"
#include "bc_io.h"
#include "bc_env.h"
#include "../audio/bc_ring.h"
#include "../audio/bc_tone.h"
#include "../crypto/bc_tls.h"
#include "bc_title.h"

#define BC_CAST_RXMAX   16384           /* one CASTV2 message */
#define BC_CAST_CHUNK   2048            /* frames converted per send */

struct bc_sender_events;

/* one HTTP client slot: its partial request line, and whether it is the
 * one pulling the stream */
typedef struct bc_cast_http {
    bc_bool up, streaming;
    uint64_t since;                     /* when it connected: one that never asks is closed */
    char req[512];
    size_t rl;
} bc_cast_http;

/* the whole Cast session: control channel, HTTP side and stream pacing */
typedef struct bc_cast {
    const bc_io *io;
    const bc_env *env;
    const struct bc_sender_events *ev;
    const bc_kernels *k;
    bc_ring *ring;
    int state, stage;
    uint32_t addr, local_addr;
    uint16_t port, http_port;
    char name[64], title[BC_TITLE_MAX];
    char token[17];                     /* random path part of the stream URLs */
    bc_tls tls;
    /* CASTV2 */
    uint8_t rx[BC_CAST_RXMAX];
    size_t rxlen, skip;
    char transport[64], session[64];
    int req_id;
    bc_bool launched_once, load_sent;
    uint64_t start_at, ping_at, heard_at, lost_at;
    /* HTTP and the stream */
    bc_cast_http http[3];
    int stream_slot;                    /* -1: nobody fetches the stream */
    bc_bool ever_streamed;
    uint64_t pace_at;
    uint32_t pace_rem, owed;
    unsigned long frames_sent, chunks, underruns;
    bc_bool last_full;
    uint64_t stream_bytes;              /* in this fetch, WAV header included */
    uint64_t reloaded_at;               /* when a LOAD renewed the stream (0: never) */
    bc_tone *tone;
    int volume;                         /* 0..100, applied to the samples */
    uint32_t gain;                      /* 0..32768 */
    uint32_t frames[BC_CAST_CHUNK];
    uint8_t out[BC_CAST_CHUNK * 4];
} bc_cast;

void bc_cast_init(bc_cast *c, const bc_io *io, const bc_env *env,
                  const struct bc_sender_events *ev, const bc_kernels *k);
void bc_cast_attach_ring(bc_cast *c, bc_ring *ring);
void bc_cast_attach_tone(bc_cast *c, bc_tone *tone);
void bc_cast_start(bc_cast *c, uint32_t addr, uint16_t port, const char *name);
void bc_cast_stop(bc_cast *c);
void bc_cast_set_volume(bc_cast *c, int percent);
/* Latin-1; read when LOAD goes out. "" for "BoingCast". */
void bc_cast_set_title(bc_cast *c, const char *title);
/* 0 idle, 1 connecting, 2 streaming (bc_state values in bc_sender.c) */
int bc_cast_state(const bc_cast *c);
void bc_cast_stats(const bc_cast *c, unsigned long *chunks, unsigned long *underruns);
unsigned long bc_cast_frames_behind(const bc_cast *c);
long bc_cast_next_deadline_us(const bc_cast *c);

void bc_cast_on_tcp_connected(bc_cast *c, bc_tcp ch, const bc_endpoint *local);
void bc_cast_on_tcp_failed(bc_cast *c, bc_tcp ch, const char *reason);
void bc_cast_on_tcp_data(bc_cast *c, bc_tcp ch, const uint8_t *d, size_t n);
void bc_cast_on_tcp_closed(bc_cast *c, bc_tcp ch, const char *reason);
void bc_cast_tick(bc_cast *c);

#endif

/* bc_sender.h - the AirPlay sender state machine, sans-I/O.
 *
 * C99 port of RaopSender from airplay2-sender-cpp. The caller provides the
 * memory (bc_sender_size() bytes, longword aligned), the io seam and the
 * environment; the host pushes events in and calls bc_sender_tick() at
 * least every 10 ms while a session is active. No sockets, no mallocs, no
 * hidden threads: just events in, bytes out, and the beam keeps running.
 */
#ifndef BC_SENDER_H
#define BC_SENDER_H

#include "bc_types.h"
#include "bc_error.h"
#include "bc_io.h"
#include "bc_env.h"
#include "../audio/bc_ring.h"
#include "../audio/bc_tone.h"

typedef struct bc_sender bc_sender;
struct bc_kernels;

/* How a receiver wants to be paired (from its mDNS flags or by hand). */
typedef enum bc_auth {
    BC_AUTH_NONE,        /* AirPlay 1, no pairing */
    BC_AUTH_PIN,         /* Apple TV: on-screen PIN once, then pair-verify */
    BC_AUTH_TRANSIENT,   /* HomePod, Mac: SRP with the fixed PIN each time */
    BC_AUTH_LEGACY,      /* old Apple TV pairing: refused with an error */
    BC_AUTH_PASSWORD,    /* AirPlay 1 with RTSP digest auth (password) */
    BC_AUTH_AUTHSETUP,   /* AirPort Express 2 MFi auth-setup: not ported, tried as NONE (#54) */
    BC_AUTH_CAST         /* not AirPlay: a Google Cast receiver (bc_cast.c) */
} bc_auth;

/* Where the session stands, from cold start to music. */
typedef enum bc_state {
    BC_ST_IDLE, BC_ST_CONNECTING, BC_ST_PAIRING, BC_ST_HANDSHAKE, BC_ST_STREAMING
} bc_state;

/* Events to the owner (engine). All fire from inside a bc_sender_* call. */
typedef struct bc_sender_events {
    void *ctx;
    /* RECORD accepted (ok) or the start failed. */
    void (*launched)(void *ctx, bc_bool ok);
    void (*closed)(void *ctx);
    /* The receiver shows a PIN; call bc_sender_submit_pin(). */
    void (*pin_wanted)(void *ctx);
    /* Long pairing maths: percent done. */
    void (*progress)(void *ctx, int percent);
    /* Failure with a code for the GUI and a detail text for the log. */
    void (*failed)(void *ctx, bc_error e, const char *detail);
    /* New credentials after a PIN pairing; the owner stores the blob. */
    void (*credentials)(void *ctx, const uint8_t *blob, size_t len);
} bc_sender_events;

/* The target: where it lives and how it wants to be greeted. */
typedef struct bc_receiver {
    uint32_t addr;              /* IPv4, host order */
    uint16_t port;
    bc_auth auth;
    bc_bool airplay2;           /* encrypted AP2 transport */
    const char *name;           /* for logs and messages */
    const uint8_t *creds;       /* stored credentials blob, or NULL */
    size_t creds_len;
    const char *password;       /* AirPlay 1 RTSP digest password, or NULL */
} bc_receiver;

/* How the receiver sees us. NULL fields keep the defaults the recipe was
 * verified with. CR and LF are removed. */
typedef struct bc_identity {
    const char *name;           /* "BoingCast" */
    const char *device_id;      /* "AA:BB:CC:DD:EE:FF" */
    const char *model;          /* "iPhone14,3" */
} bc_identity;

/* Setup: how much memory to hand over, then build the sender in it. */
size_t bc_sender_size(void);
bc_sender *bc_sender_init(void *mem, const bc_io *io, const bc_env *env,
                          const bc_sender_events *ev,
                          const struct bc_kernels *k);
void bc_sender_set_identity(bc_sender *s, const bc_identity *id);
/* Fail when the receiver's SRP proof or pair-verify signature is wrong
 * (default: log and continue, as the C++ sender). */
void bc_sender_set_strict(bc_sender *s, bc_bool strict);
/* Audio source: 44.1 kHz stereo frames (L in the high 16 bits). NULL plays
 * silence. */
void bc_sender_attach_ring(bc_sender *s, bc_ring *ring);
/* Bass and treble for what is sent (AirPlay and Google Cast), or NULL. */
void bc_sender_attach_tone(bc_sender *s, bc_tone *tone);

/* Session control: start, stop, and the PIN round-trip. */
void bc_sender_start(bc_sender *s, const bc_receiver *r);
void bc_sender_stop(bc_sender *s);
void bc_sender_submit_pin(bc_sender *s, const char *pin);
bc_bool bc_sender_waiting_for_pin(const bc_sender *s);
/* 0..100; sent now when streaming, otherwise when RECORD is accepted. */
void bc_sender_set_volume(bc_sender *s, int percent);
bc_state bc_sender_state(const bc_sender *s);
/* Title, artist, album and optional cover art shown on the receiver. The
 * cover bytes are not copied and must stay valid while streaming. */
void bc_sender_set_now_playing(bc_sender *s, const char *title, const char *artist,
                               const char *album, const uint8_t *cover,
                               size_t cover_len, const char *mime);
/* Google Cast only: the title the next LOAD carries (Latin-1). */
void bc_sender_set_cast_title(bc_sender *s, const char *title);
/* Pacing: how often the audio timer runs and how many packets one run may
 * send to catch up (default 8 ms / 16, as the C++ sender). Larger intervals
 * mean fewer wake-ups on slow machines; the receiver buffers 2 s. */
void bc_sender_set_pacing(bc_sender *s, unsigned long interval_us, int max_per_tick);

/* Counters since start: audio packets sent, packets resent on request,
 * underruns (gaps: a packet that ran short right after a full one; the
 * silence of a stream that nothing feeds does not count). */
void bc_sender_stats(const bc_sender *s, unsigned long *packets,
                     unsigned long *retransmits, unsigned long *underruns);
/* While streaming: how many frames the sender is behind the clock (0 when on
 * time or not streaming). A lag that keeps growing means the network or the
 * CPU cannot keep up. */
unsigned long bc_sender_frames_behind(const bc_sender *s);
/* Microseconds until the next timer, or -1 when none is armed. */
long bc_sender_next_deadline_us(const bc_sender *s);

/* Host events: the outside world knocking on our door. */
void bc_sender_on_tcp_connected(bc_sender *s, bc_tcp ch,
                                const bc_endpoint *local, const bc_endpoint *peer);
void bc_sender_on_tcp_failed(bc_sender *s, bc_tcp ch, const char *reason);
void bc_sender_on_tcp_data(bc_sender *s, bc_tcp ch, const uint8_t *data, size_t len);
/* reason NULL for an orderly close (FIN), text for a socket error. */
void bc_sender_on_tcp_closed(bc_sender *s, bc_tcp ch, const char *reason);
void bc_sender_on_udp(bc_sender *s, bc_udp sock, const uint8_t *data, size_t len,
                      const bc_endpoint *from);
void bc_sender_tick(bc_sender *s);

/* Credentials blob (opaque to the owner). */
#define BC_CREDS_MAX 200

#endif

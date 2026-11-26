/* bc_sender.h - the AirPlay sender state machine, sans-I/O.
 *
 * C99 port of RaopSender from airplay2-sender-cpp. The caller provides the
 * memory (bc_sender_size() bytes, longword aligned), the io seam and the
 * environment; the host pushes events in and calls bc_sender_tick() at
 * least every 10 ms while a session is active.
 */
#ifndef BC_SENDER_H
#define BC_SENDER_H

#include "bc_types.h"
#include "bc_error.h"
#include "bc_io.h"
#include "bc_env.h"

typedef struct bc_sender bc_sender;
struct bc_kernels;

/* How a receiver wants to be paired (from its mDNS flags or by hand). */
typedef enum bc_auth {
    BC_AUTH_NONE,        /* AirPlay 1, no pairing */
    BC_AUTH_PIN,         /* Apple TV: on-screen PIN once, then pair-verify */
    BC_AUTH_TRANSIENT,   /* HomePod, Mac: SRP with the fixed PIN each time */
    BC_AUTH_LEGACY       /* old Apple TV pairing: refused with an error */
} bc_auth;

typedef enum bc_state {
    BC_ST_IDLE, BC_ST_CONNECTING, BC_ST_PAIRING, BC_ST_WAIT_PIN,
    BC_ST_SETUP, BC_ST_STREAMING, BC_ST_STOPPING, BC_ST_FAILED
} bc_state;

/* Events to the owner (engine). */
typedef struct bc_sender_events {
    void *ctx;
    void (*state)(void *ctx, bc_state st);
    void (*pin_wanted)(void *ctx);
    void (*progress)(void *ctx, int percent);       /* long pairing maths */
    void (*failed)(void *ctx, bc_error e);
    void (*volume)(void *ctx, int percent);         /* changed on the receiver */
    /* New credentials after a PIN pairing; the owner stores them. */
    void (*credentials)(void *ctx, const uint8_t *blob, size_t len);
} bc_sender_events;

typedef struct bc_receiver {
    uint32_t addr;
    uint16_t port;
    bc_auth auth;
    const char *name;           /* for logs and the device-info message */
    const uint8_t *creds;       /* stored credentials, or NULL */
    size_t creds_len;
} bc_receiver;

size_t bc_sender_size(void);
bc_sender *bc_sender_init(void *mem, const bc_io *io, const bc_env *env,
                          const bc_sender_events *ev,
                          const struct bc_kernels *k);

void bc_sender_start(bc_sender *s, const bc_receiver *r);
void bc_sender_stop(bc_sender *s);
void bc_sender_submit_pin(bc_sender *s, const char *pin);
void bc_sender_set_volume(bc_sender *s, int percent);
bc_state bc_sender_state(const bc_sender *s);

/* Audio in: interleaved 16-bit stereo at 44.1 kHz, big-endian host order.
 * Returns the frames taken (the rest when the batch is full). */
size_t bc_sender_feed(bc_sender *s, const int16_t *frames, size_t count);

/* Host events. */
void bc_sender_on_tcp_connected(bc_sender *s, bc_tcp ch,
                                const bc_endpoint *local, const bc_endpoint *peer);
void bc_sender_on_tcp_failed(bc_sender *s, bc_tcp ch, bc_error e);
void bc_sender_on_tcp_data(bc_sender *s, bc_tcp ch, const uint8_t *data, size_t len);
void bc_sender_on_tcp_closed(bc_sender *s, bc_tcp ch);
void bc_sender_on_udp(bc_sender *s, bc_udp sock, const uint8_t *data, size_t len,
                      const bc_endpoint *from);
void bc_sender_tick(bc_sender *s);

#endif

/* bc_engine.h - the main loop's best friend: one streaming session and its
 * audio feed, shared by the CLI, the commodity and (later) the AHI driver's
 * feed. The engine owns the sender, the frame ring and the optional WAV
 * source; the owner just keeps calling bc_engine_poll() in its loop, like a
 * vertical-blank handler that never misses a frame. */
#ifndef BC_ENGINE_H
#define BC_ENGINE_H

#include "../host/bc_host.h"
#include "../net/bc_mdns.h"

typedef enum bc_engine_state {
    BC_ENG_IDLE, BC_ENG_CONNECTING, BC_ENG_PAIRING, BC_ENG_WAIT_PIN,
    BC_ENG_STREAMING, BC_ENG_FAILED
} bc_engine_state;

typedef struct bc_engine bc_engine;

typedef struct bc_engine_events {
    void *ctx;
    void (*state)(void *ctx, bc_engine_state st);
    void (*pin_wanted)(void *ctx);
    void (*progress)(void *ctx, int percent);
    void (*failed)(void *ctx, bc_error e, const char *detail);
} bc_engine_events;

bc_engine *bc_engine_open(bc_host *h, const bc_engine_events *ev);
void bc_engine_close(bc_engine *e);

/* Start a session (stored credentials are looked up per address). */
int bc_engine_connect(bc_engine *e, const bc_receiver *r);
void bc_engine_stop(bc_engine *e);
void bc_engine_submit_pin(bc_engine *e, const char *pin);
void bc_engine_set_volume(bc_engine *e, int percent);
int bc_engine_volume(const bc_engine *e);

/* Audio: a WAV file (played from the start, then the engine reports done),
 * or frames written by the caller. */
int bc_engine_play_wav(bc_engine *e, const char *path, const char **err);
uint32_t bc_engine_write(bc_engine *e, const uint32_t *frames, uint32_t n);
uint32_t bc_engine_buffered(const bc_engine *e);
/* True once a WAV has been played to the end (and the receiver's buffer
 * drained). */
bc_bool bc_engine_wav_done(const bc_engine *e);

/* One tick: wait up to max_us for network events and timers, run them, top
 * up the stream from the WAV. Returns 1 on Ctrl-C, else 0. */
int bc_engine_poll(bc_engine *e, long max_us);

bc_engine_state bc_engine_state_of(const bc_engine *e);
void bc_engine_stats(const bc_engine *e, unsigned long *packets, unsigned long *retransmits,
                     unsigned long *underruns);
/* Packets of the current session the network stack would not take. */
unsigned long bc_engine_send_failures(const bc_engine *e);
const char *bc_engine_receiver_name(const bc_engine *e);
/* "streaming to Kitchen (AirPlay 2)" and similar, for STATUS and the GUI. */
void bc_engine_status(const bc_engine *e, char *out, size_t cap);

/* Look up receivers on the network (2 s). mdns_server may be NULL. */
int bc_engine_browse(bc_engine *e, const char *mdns_server, bc_mdns_receiver *out,
                     int max, char *how, size_t howcap);

#endif

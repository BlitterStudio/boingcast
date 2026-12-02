/* bc_host.h - the hardware abstraction layer, demo-engine style: what a
 * platform provides to the engine and the CLI. The io and env seams, a poll
 * loop that feeds network events into the sender, and a few console helpers.
 * Two implementations, one contract: host/posix (PC, tests) and host/amiga
 * (bsdsocket.library, timer.device, ENV:). */
#ifndef BC_HOST_H
#define BC_HOST_H

#include "../core/bc_sender.h"

typedef struct bc_host bc_host;

/* Returns NULL with a message in err (e.g. no TCP/IP stack). */
bc_host *bc_host_open(char *err, size_t errcap);
void bc_host_close(bc_host *h);

const bc_io *bc_host_io(bc_host *h);
const bc_env *bc_host_env(bc_host *h);
/* The sender that receives this host's network events. */
void bc_host_attach(bc_host *h, bc_sender *s);

/* The heartbeat: wait up to timeout_us (or until a socket is ready), then
 * dispatch what arrived to the sender. Returns 1 when the user asked to stop
 * (Ctrl-C), else 0. */
int bc_host_poll(bc_host *h, long timeout_us);

/* Extra signals (AmigaOS signal bits) that end bc_host_poll() early, e.g.
 * the commodity and ARexx ports. bc_host_signals() returns and clears the
 * ones that arrived. No-ops on POSIX. */
void bc_host_set_wait_signals(bc_host *h, uint32_t mask);
uint32_t bc_host_signals(bc_host *h);

/* Hand the frame ring to the AHI driver (AmigaOS) while a stream runs;
 * NULL withdraws it and waits until the driver lets go. No yanking the
 * buffer out from under a running mixer. */
void bc_host_publish_ring(bc_host *h, bc_ring *ring);
/* The engine writes the ring itself (file playback): keep the driver out. */
void bc_host_hold_ring(bc_host *h, bc_bool hold);
/* Mirror mode: a second ring the driver also fills (NULL to stop). */
void bc_host_publish_mirror(bc_host *h, bc_ring *ring);

/* Dotted quad or host name to an IPv4 address (host order). 0 on success. */
int bc_host_resolve(bc_host *h, const char *name, uint32_t *addr);

/* Sonar ping: listen for receivers for window_ms, collecting into cat.
 * server = 0 uses multicast (join 224.0.0.251 on 5353, else a one-shot query
 * from a free port, RFC 6762 6.7); otherwise the query goes to server:port
 * directly (RFC 6762 5.5, for stacks without multicast).
 * One search, taken step by step: start it, then step until it returns 0.
 * The caller owns the struct (it must not move) and the catalog. While one
 * runs, bc_host_poll() also wakes up for its answers. */
struct bc_mdns_catalog;
typedef struct bc_host_search {
    bc_bool running, joined, qu, direct, sent_again;
    long fd;
    uint32_t start, window, last_a, dst;    /* times in ms */
    uint16_t dport;
    uint16_t a_next;                        /* where the next A questions start */
    struct bc_mdns_catalog *cat;
} bc_host_search;

/* 0, or -1 on a socket error (nothing is left open then). */
int bc_host_search_start(bc_host *h, bc_host_search *s, long window_ms, uint32_t server,
                         uint16_t port, struct bc_mdns_catalog *cat);
/* Wait up to wait_ms for an answer (0: not at all), take what is there, ask
 * again when it is time. 1 while the window is open, 0 when it has closed
 * (and the socket with it). */
int bc_host_search_step(bc_host *h, bc_host_search *s, long wait_ms);
/* End it at any time; harmless when it is not running. */
void bc_host_search_stop(bc_host *h, bc_host_search *s);
/* A short note on how it asked. */
const char *bc_host_search_how(const bc_host_search *s);

/* Console. read_line returns the length, or -1 on break/EOF. */
void bc_host_print(bc_host *h, const char *text);
int bc_host_read_line(bc_host *h, const char *prompt, char *buf, size_t cap);

/* UDP packets the stack refused even after a retry (since open). */
unsigned long bc_host_udp_failed(const bc_host *h);

/* The selected crypto kernels (self-tested at open). */
const struct bc_kernels *bc_host_kernels(bc_host *h);

/* Seed material for the random generator (as much as the platform has). */
void bc_host_entropy(bc_host *h, uint8_t *out, size_t len);

#endif

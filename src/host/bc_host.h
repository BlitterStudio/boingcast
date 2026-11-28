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

/* Sonar ping: browse for AirPlay receivers for window_ms into cat. server = 0 uses
 * multicast (join 224.0.0.251 on 5353, else a one-shot query from a free
 * port, RFC 6762 6.7); otherwise the query goes to server:port directly
 * (RFC 6762 5.5, for stacks without multicast). how gets a short note on
 * what worked. Returns the number of receivers, or -1 on a socket error. */
struct bc_mdns_catalog;
int bc_host_mdns_browse(bc_host *h, long window_ms, uint32_t server, uint16_t port,
                        struct bc_mdns_catalog *cat, char *how, size_t howcap);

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

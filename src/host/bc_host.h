/* bc_host.h - what a platform provides to the engine and the CLI: the io and
 * env seams, a poll loop that feeds network events into the sender, and a
 * few console helpers. Implementations: host/posix (PC, tests) and
 * host/amiga (bsdsocket.library, timer.device, ENV:). */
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

/* Wait up to timeout_us (or until a socket is ready), dispatch what arrived
 * to the sender. Returns 1 when the user asked to stop (Ctrl-C), else 0. */
int bc_host_poll(bc_host *h, long timeout_us);

/* Dotted quad or host name to an IPv4 address (host order). 0 on success. */
int bc_host_resolve(bc_host *h, const char *name, uint32_t *addr);

/* Console. read_line returns the length, or -1 on break/EOF. */
void bc_host_print(bc_host *h, const char *text);
int bc_host_read_line(bc_host *h, const char *prompt, char *buf, size_t cap);

/* The selected crypto kernels (self-tested at open). */
const struct bc_kernels *bc_host_kernels(bc_host *h);

/* Seed material for the random generator (as much as the platform has). */
void bc_host_entropy(bc_host *h, uint8_t *out, size_t len);

#endif

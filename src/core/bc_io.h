/* bc_io.h - the network seam the core sends through.
 *
 * The core owns no socket. It calls these functions; the host reports what
 * happened through bc_sender_on_tcp_connected(), _on_tcp_data(), etc.
 * Pure state machine on this side, bsdsocket.library on the other, and a
 * clean function-pointer table in between. Mirrors RaopIo of
 * airplay2-sender-cpp.
 */
#ifndef BC_IO_H
#define BC_IO_H

#include "bc_types.h"

/* Fixed socket slots of one session. */
/* HTTP0..2: connections a receiver opened to us (Google Cast fetches the
 * stream and the cover picture over HTTP). */
typedef enum bc_tcp { BC_TCP_CONTROL, BC_TCP_EVENT, BC_TCP_HTTP0, BC_TCP_HTTP1, BC_TCP_HTTP2,
                      BC_TCP_COUNT } bc_tcp;
typedef enum bc_udp { BC_UDP_AUDIO, BC_UDP_CONTROL, BC_UDP_TIMING, BC_UDP_COUNT } bc_udp;

/* IPv4 endpoint, address in host byte order. */
typedef struct bc_endpoint {
    uint32_t addr;
    uint16_t port;
} bc_endpoint;

typedef struct bc_io {
    void *ctx;
    /* Start a non-blocking connect; completion comes back later. */
    void (*tcp_connect)(void *ctx, bc_tcp ch, uint32_t addr, uint16_t port);
    /* Queue bytes; the host copies them before returning. */
    void (*tcp_send)(void *ctx, bc_tcp ch, const uint8_t *data, size_t len);
    /* flush: send what is queued, then close. No-op on a closed slot. */
    void (*tcp_close)(void *ctx, bc_tcp ch, bc_bool flush);
    /* Bind an ephemeral UDP port; returns it, or 0 on failure. */
    uint16_t (*udp_bind)(void *ctx, bc_udp s);
    void (*udp_send)(void *ctx, bc_udp s, const bc_endpoint *to,
                     const uint8_t *data, size_t len);
    void (*udp_close)(void *ctx, bc_udp s);
    /* Listen for TCP connections on a free port; returns it, or 0. Each
     * connection that comes in lands in a free HTTP slot and is reported
     * with bc_sender_on_tcp_connected(); with no slot free it is refused. */
    uint16_t (*tcp_listen)(void *ctx);
    void (*tcp_unlisten)(void *ctx);
    /* Bytes queued in a slot that the network has not taken yet. */
    size_t (*tcp_queued)(void *ctx, bc_tcp ch);
} bc_io;

#endif

/* bc_audio_port.h - how boingcast.audio finds BoingCast's stream.
 *
 * The rendezvous point between two separately loaded binaries: a public
 * MsgPort that is never used for messages, only as a named, findable
 * mailbox with a ring hanging off it.
 *
 * While BoingCast streams, it publishes a port with this name. The driver
 * finds it with FindPort() under Forbid(), takes the semaphore shared while
 * it writes, and writes mixed frames (44.1 kHz, L in the high 16 bits) into
 * the ring. BoingCast removes the port first, then takes the semaphore
 * exclusively before it frees the ring. */
#ifndef BC_AUDIO_PORT_H
#define BC_AUDIO_PORT_H

#define BC_AUDIO_PORT_NAME "BoingCast.audio"
#define BC_AUDIO_PORT_MAGIC 0x42434150UL    /* 'BCAP': no stray port of the same name fools us */

#ifdef BC_AMIGA
#include <exec/ports.h>
#include <exec/semaphores.h>
#include "../audio/bc_ring.h"

typedef struct bc_audio_port {
    struct MsgPort port;
    struct SignalSemaphore lock;
    ULONG magic;
    bc_ring *ring;
    bc_ring *mirror;            /* mirror mode: a second copy, or NULL */
    ULONG rate;                 /* always 44100 */
    volatile ULONG frames_in;   /* counters for the About window */
    volatile ULONG frames_dropped;
    /* the ring has one writer: the first driver task to feed it claims it
     * (others discard), and BoingCast holds it off while it plays a file */
    struct Task *volatile writer;
    volatile ULONG hold;
} bc_audio_port;
#endif

#endif

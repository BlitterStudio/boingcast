/* bc_mirror.c - mirror mode: play the mix BoingCast streams also on a local
 * sound card, through an ahi.device unit the user sets to that card.
 *
 * boingcast.audio writes every mixed frame into a second ring when one is
 * published (bc_audio_port.mirror). This player sends it to ahi.device with
 * two linked CMD_WRITE requests of 100 ms each. In sync mode it first lets
 * the ring fill up to the AirPlay latency (1.5 s), so the room with the
 * receiver and the room with the Amiga hear the same moment; direct mode
 * starts at once. The local card's crystal and the E-clock drift apart by a
 * few ppm: when the fill leaves its window, one frame per buffer is dropped
 * or repeated, so the card's clock stays the master of the local output. */
#include <exec/types.h>
#include <exec/memory.h>
#include <devices/ahi.h>
#include <proto/exec.h>
#include <string.h>

#include "bc_mirror.h"

#define CHUNK       4410UL          /* frames per request: 100 ms */
#define RING        (1UL << 18)     /* about 6 s */
#define SYNC_DELAY  66150UL         /* the sender's latency: 22050 + 44100 */
#define WINDOW      4410UL

struct bc_mirror {
    struct MsgPort *port;
    struct AHIRequest *req[2];
    struct AHIRequest *link;
    bc_bool busy[2], started, device_open;
    bc_bool resync;                 /* the ring ran dry: start again at the full delay */
    WORD *buf[2];
    bc_ring ring;
    uint32_t *store;
    uint32_t tmp[CHUNK + 1];
    ULONG target;
    ULONG dropped, repeated, underruns;
};

bc_mirror *bc_mirror_open(int unit, bc_bool sync)
{
    bc_mirror *m = (bc_mirror *)AllocVec(sizeof *m, MEMF_PUBLIC | MEMF_CLEAR);
    int i;
    if (!m) return NULL;
    m->store = (uint32_t *)AllocVec(RING * 4, MEMF_PUBLIC | MEMF_CLEAR);
    m->buf[0] = (WORD *)AllocVec(CHUNK * 4, MEMF_PUBLIC | MEMF_CLEAR);
    m->buf[1] = (WORD *)AllocVec(CHUNK * 4, MEMF_PUBLIC | MEMF_CLEAR);
    m->port = CreateMsgPort();
    if (!m->store || !m->buf[0] || !m->buf[1] || !m->port) { bc_mirror_close(m); return NULL; }
    m->req[0] = (struct AHIRequest *)CreateIORequest(m->port, sizeof(struct AHIRequest));
    if (!m->req[0]) { bc_mirror_close(m); return NULL; }
    m->req[0]->ahir_Version = 4;
    if (OpenDevice((STRPTR)AHINAME, (ULONG)unit, (struct IORequest *)m->req[0], 0)) {
        bc_mirror_close(m);
        return NULL;
    }
    m->device_open = BC_TRUE;
    m->req[1] = (struct AHIRequest *)AllocVec(sizeof(struct AHIRequest), MEMF_PUBLIC);
    if (!m->req[1]) { bc_mirror_close(m); return NULL; }
    CopyMem(m->req[0], m->req[1], sizeof(struct AHIRequest));
    bc_ring_init(&m->ring, m->store, RING);
    m->target = sync ? SYNC_DELAY : CHUNK * 2;
    for (i = 0; i < 2; i++) m->busy[i] = BC_FALSE;
    return m;
}

bc_ring *bc_mirror_ring(bc_mirror *m) { return &m->ring; }

ULONG bc_mirror_signal(bc_mirror *m) { return m ? 1UL << m->port->mp_SigBit : 0; }

/* Take CHUNK frames from the ring into buf, adjusting by one frame when the
 * fill has drifted out of its window. */
static void fill(bc_mirror *m, WORD *buf)
{
    ULONG have = bc_ring_fill(&m->ring), want = CHUNK, got, i;
    ULONG centre = m->target - CHUNK;       /* the fill just before a read, in step */
    if (have > centre + WINDOW) { want = CHUNK + 1; m->dropped++; }           /* local card slower */
    else if (have + WINDOW < centre && have >= CHUNK) { want = CHUNK - 1; m->repeated++; }
    got = bc_ring_read(&m->ring, m->tmp, want);
    if (want == CHUNK + 1 && got == want) got = CHUNK;                         /* drop the last */
    if (want == CHUNK - 1 && got == want) { m->tmp[CHUNK - 1] = m->tmp[CHUNK - 2]; got = CHUNK; }
    if (got < CHUNK) {
        m->underruns++;
        /* the program stopped feeding (a pause, the next track): one frame per
         * buffer would take hours to win the delay back, so start over */
        if (got < CHUNK / 2) m->resync = BC_TRUE;
    }
    for (i = 0; i < CHUNK; i++) {
        uint32_t f = i < got ? m->tmp[i] : 0;
        buf[2 * i] = (WORD)(f >> 16);
        buf[2 * i + 1] = (WORD)(f & 0xFFFF);
    }
}

static void send(bc_mirror *m, int i)
{
    struct AHIRequest *r = m->req[i];
    fill(m, m->buf[i]);
    r->ahir_Std.io_Message.mn_Node.ln_Pri = 0;
    r->ahir_Std.io_Command = CMD_WRITE;
    r->ahir_Std.io_Data = m->buf[i];
    r->ahir_Std.io_Length = CHUNK * 4;
    r->ahir_Std.io_Offset = 0;
    r->ahir_Type = AHIST_S16S;
    r->ahir_Frequency = 44100;
    r->ahir_Volume = 0x10000;
    r->ahir_Position = 0x8000;
    r->ahir_Link = m->link;           /* gapless: queued behind the other one */
    SendIO((struct IORequest *)r);
    m->link = r;
    m->busy[i] = BC_TRUE;
}

void bc_mirror_poll(bc_mirror *m)
{
    int i;
    if (!m) return;
    if (!m->started) {
        if (bc_ring_fill(&m->ring) < m->target) return;
        m->started = BC_TRUE;
        send(m, 0);
        send(m, 1);
        return;
    }
    for (i = 0; i < 2; i++)
        if (m->busy[i] && CheckIO((struct IORequest *)m->req[i])) {
            WaitIO((struct IORequest *)m->req[i]);
            m->busy[i] = BC_FALSE;
            if (m->link == m->req[i]) m->link = NULL;
            if (!m->resync) send(m, i);
        }
    if (m->resync && !m->busy[0] && !m->busy[1]) {   /* both played out: wait for the delay again */
        m->resync = BC_FALSE;
        m->started = BC_FALSE;
        m->link = NULL;
    }
}

void bc_mirror_stats(const bc_mirror *m, ULONG *dropped, ULONG *repeated, ULONG *underruns)
{
    *dropped = m->dropped;
    *repeated = m->repeated;
    *underruns = m->underruns;
}

void bc_mirror_close(bc_mirror *m)
{
    int i;
    if (!m) return;
    for (i = 0; i < 2; i++)
        if (m->req[i] && m->busy[i]) {
            AbortIO((struct IORequest *)m->req[i]);
            WaitIO((struct IORequest *)m->req[i]);
        }
    if (m->device_open) CloseDevice((struct IORequest *)m->req[0]);
    if (m->req[1]) FreeVec(m->req[1]);
    if (m->req[0]) DeleteIORequest((struct IORequest *)m->req[0]);
    if (m->port) DeleteMsgPort(m->port);
    if (m->buf[0]) FreeVec(m->buf[0]);
    if (m->buf[1]) FreeVec(m->buf[1]);
    if (m->store) FreeVec(m->store);
    FreeVec(m);
}

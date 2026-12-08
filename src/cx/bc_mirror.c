/* bc_mirror.c - mirror mode: play the mix BoingCast streams also on the
 * Amiga's own sound, at the same time as the receiver (or at once). The
 * stream goes out over the air and comes home to the local card too.
 *
 * boingcast.audio writes every mixed frame into a second ring when one is
 * published (bc_audio_port.mirror): BoingCast's AHI driver is the gateway,
 * and this file plays the copy on one of these outputs:
 *
 *   - an ahi.device unit the user set to a card (Paula, Prelude, Toccata,
 *     AmiGUS through its AHI driver ...): two linked CMD_WRITE requests of
 *     50 ms each;
 *   - an AmiGUS card directly, through amigus.library: the PCM part's
 *     playback FIFO (2048 frames), filled from its watermark interrupt. The
 *     FIFO fill is known to the frame, so the delay is too, and nothing of
 *     AHI's own buffering comes in between. The library calls and the
 *     interrupt feeding follow ProTracker 4.1 (src/sys/amigus41.asm);
 *     the PCM register layout is the one the AmiGUS AHI driver uses.
 *   - a ZZ9000AX, through a direct ring the ZZ9000's firmware leases on
 *     its audio fabric (zz9k.library; the protocol is bc_zzring.c): a
 *     process of its own keeps about 160 ms on the card, the card's
 *     credits are its clock, and the card mixes it with whatever else
 *     plays there (the ZZ9000AX's own AHI driver, for one).
 *
 * The delay: in step, the local sound waits as long as the receiver
 * buffers (the sender's 1.5 s); at once, as little as the output needs.
 * The user's fine tuning (bc_mirror_set_offset, -500..+1000 ms) is added
 * to that and takes effect at once: silence is put in, or frames are
 * skipped. The local card's crystal and the E-clock drift apart by a few
 * ppm: when the ring's fill leaves its window around the target, one frame
 * per block is dropped or repeated, so the card's clock stays the master of
 * the local output. All that bookkeeping lives in bc_mirror_core.c; this
 * file is just the metal. */
#include <exec/types.h>
#include <exec/memory.h>
#include <utility/hooks.h>
#include <devices/ahi.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <string.h>

#include "bc_mirror.h"
#include "bc_offload.h"
#include "../audio/bc_mirror_core.h"
#include "../host/amiga/bc_zz9k.h"
#include <devices/timer.h>

#define RATE        44100UL
#define CHUNK       2205UL          /* AHI: frames per request, 50 ms */
#define RING        (1UL << 18)     /* about 6 s */

/* AmiGUS PCM part (registers relative to agus_PcmBase): the register map */
#define AG_INT_CONTROL   0x00       /* write: bit 15 set (1) or clear (0) the given flags */
#define AG_INT_ENABLE    0x02
#define AG_PLAY_FORMAT   0x04
#define AG_PLAY_RATE     0x06
#define AG_PLAY_RESET    0x08       /* strobe */
#define AG_PLAY_WTMK     0x0A       /* in words */
#define AG_PLAY_WRITE    0x0C       /* long: one stereo 16-bit frame */
#define AG_PLAY_USAGE    0x10       /* words in the FIFO */
#define AG_F_EMPTY       0x0001
#define AG_F_FULL        0x0002
#define AG_F_WTMK        0x0004
#define AG_F_SET         0x8000
#define AG_FMT_S16       0x0003     /* stereo, 16 bit, big-endian, signed */
#define AG_RATE_44100    0x0006
#define AG_RATE_INTERP   0x4000
#define AG_RATE_ON       0x8000
#define AG_FIFO_WORDS    4096UL
#define AG_FIFO_FRAMES   2048UL
#define AG_WTMK_WORDS    2048UL     /* interrupt at half full: 23 ms of room */
#define AG_FLAG_PCM      0x0001
#define AG_BUSY          0x0100     /* error: in use (| the busy parts) */

/* bare-metal register pokes (expect a bc_mirror *m in scope) */
#define AG_R16(o)    (*(volatile UWORD *)(m->pcm + (o)))
#define AG_W16(o, v) (*(volatile UWORD *)(m->pcm + (o)) = (UWORD)(v))
#define AG_W32(o, v) (*(volatile ULONG *)(m->pcm + (o)) = (ULONG)(v))

struct AmiGUSCard {                 /* the start of amigus.library's struct AmiGUS */
    APTR pcm_base, wavetable_base, codec_base;
};

/* amigus.library calls as vbcc inline stubs: straight jsr through the LVO
 * table, no proto headers needed */
static APTR ag_FindCard(__reg("a6") struct Library *b, __reg("a0") APTR prev) = "\tjsr\t-30(a6)";
static ULONG ag_ReserveCard(__reg("a6") struct Library *b, __reg("a0") APTR card, __reg("d0") LONG which,
                            __reg("d1") APTR owner) = "\tjsr\t-36(a6)";
static void ag_FreeCard(__reg("a6") struct Library *b, __reg("a0") APTR card, __reg("d0") LONG which,
                        __reg("d1") APTR owner) = "\tjsr\t-42(a6)";
static ULONG ag_InstallInterrupt(__reg("a6") struct Library *b, __reg("a0") APTR card, __reg("d0") LONG which,
                                 __reg("d1") APTR owner, __reg("d2") APTR handler,
                                 __reg("d3") APTR data) = "\tjsr\t-48(a6)";
static void ag_RemoveInterrupt(__reg("a6") struct Library *b, __reg("a0") APTR card, __reg("d0") LONG which,
                               __reg("d1") APTR owner) = "\tjsr\t-54(a6)";

/* ahi.device as a library (its device base is the library base) */
static struct AHIAudioCtrl *ll_AllocAudio(__reg("a6") struct Library *b, __reg("a1") struct TagItem *t) = "\tjsr\t-42(a6)";
static void ll_FreeAudio(__reg("a6") struct Library *b, __reg("a2") struct AHIAudioCtrl *c) = "\tjsr\t-48(a6)";
static ULONG ll_ControlAudio(__reg("a6") struct Library *b, __reg("a2") struct AHIAudioCtrl *c,
                             __reg("a1") struct TagItem *t) = "\tjsr\t-60(a6)";
static void ll_SetVol(__reg("a6") struct Library *b, __reg("d0") ULONG ch, __reg("d1") LONG vol, __reg("d2") LONG pan,
                      __reg("a2") struct AHIAudioCtrl *c, __reg("d3") ULONG fl) = "\tjsr\t-66(a6)";
static void ll_SetFreq(__reg("a6") struct Library *b, __reg("d0") ULONG ch, __reg("d1") ULONG f,
                       __reg("a2") struct AHIAudioCtrl *c, __reg("d2") ULONG fl) = "\tjsr\t-72(a6)";
static void ll_SetSound(__reg("a6") struct Library *b, __reg("d0") ULONG ch, __reg("d1") ULONG snd, __reg("d2") ULONG off,
                        __reg("d3") LONG len, __reg("a2") struct AHIAudioCtrl *c, __reg("d4") ULONG fl) = "\tjsr\t-78(a6)";
static ULONG ll_LoadSound(__reg("a6") struct Library *b, __reg("d0") ULONG snd, __reg("d1") ULONG type,
                          __reg("a0") APTR info, __reg("a2") struct AHIAudioCtrl *c) = "\tjsr\t-90(a6)";

struct bc_mirror {
    int kind;                       /* BC_MIRROR_AMIGUS, or an AHI unit (0-3) */
    bc_mirror_core c;               /* ring, delay, drift (src/audio/bc_mirror_core.c) */
    uint32_t *store;
    /* AHI */
    struct MsgPort *port;
    struct AHIRequest *req[2];
    struct AHIRequest *link;
    bc_bool busy[2], device_open;
    int unit;
    /* an AHI mode through ahi.device's own interface: two sounds of CHUNK
     * frames, the one that is not playing refilled when the other starts */
    ULONG mode;
    struct Library *ahib;
    struct AHIAudioCtrl *actrl;
    struct Hook hook;
    struct AHISampleInfo si[2];
    volatile int next;              /* the sound the hook sees starting next */
    bc_bool playing_ll;
    /* AHI drivers note the task that allocates the audio and signal it from
     * Start and Stop (the pattern of AHI's own example drivers), so one
     * helper does all of it and lives as long as the mode plays */
    struct Task *lltask;
    bc_bool helper;                 /* a helper owns the mode */
    bc_bool ll_done;                /* main task: its done call has run */
    volatile bc_bool ll_gone;       /* helper: everything is closed again */
    LONG open_rc;                   /* OpenDevice's answer, from the helper */
    bc_bool opening, closing, failed;   /* opening: the helper is still in OpenDevice */
    WORD *buf[2];
    uint32_t tmp[CHUNK];
    /* AmiGUS */
    struct Library *ag_lib;
    APTR ag_card;
    volatile UBYTE *pcm;
    bc_bool reserved, irq_on;
    volatile bc_bool playing;
    uint32_t agtmp[AG_FIFO_FRAMES];
    /* ZZ9000AX: the lease lives in its own process */
    struct Process *volatile zztask;
    volatile bc_bool zz_quit, zz_gone, zz_wait;
    char zz_why[48];                    /* why it waits, or failed */
    bc_zzax zx;
    uint32_t zztmp[1024];
};

static char mirror_err[48];
static int ll_live;                 /* helpers that own a mode right now */
static const char ag_owner[] = "BoingCast";

const char *bc_mirror_error(void) { return mirror_err; }

/* ------------------------------------------------------------ AHI */

/* one 50 ms block from the core into request i, unpacked to interleaved
 * 16-bit words, and off it goes linked behind the other request */
static void ahi_send(bc_mirror *m, int i)
{
    struct AHIRequest *r = m->req[i];
    ULONG k;
    bc_mirror_core_take(&m->c, m->tmp, CHUNK);
    for (k = 0; k < CHUNK; k++) {
        m->buf[i][2 * k] = (WORD)(m->tmp[k] >> 16);
        m->buf[i][2 * k + 1] = (WORD)(m->tmp[k] & 0xFFFF);
    }
    r->ahir_Std.io_Message.mn_Node.ln_Pri = 0;
    r->ahir_Std.io_Command = CMD_WRITE;
    r->ahir_Std.io_Data = m->buf[i];
    r->ahir_Std.io_Length = CHUNK * 4;
    r->ahir_Std.io_Offset = 0;
    r->ahir_Type = AHIST_S16S;
    r->ahir_Frequency = RATE;
    r->ahir_Volume = 0x10000;
    r->ahir_Position = 0x8000;
    r->ahir_Link = m->link;           /* gapless: queued behind the other one */
    SendIO((struct IORequest *)r);
    m->link = r;
    m->busy[i] = BC_TRUE;
}

/* OpenDevice runs in a helper process (bc_offload): the unit's driver may
 * put up a requester in there (an AmiGUS that ProTracker holds), and the
 * stream must not wait for that click. */
static void ahi_open_work(void *arg)
{
    bc_mirror *m = (bc_mirror *)arg;
    m->open_rc = OpenDevice((STRPTR)AHINAME, (ULONG)m->unit, (struct IORequest *)m->req[0], 0);
}

/* The mode: ahi.device without a unit, then an audio control of our own
 * (this loads the mode's driver, which may put up a requester: in the
 * helper that stops nothing else). */
static void ll_setup(bc_mirror *m)
{
    m->open_rc = OpenDevice((STRPTR)AHINAME, AHI_NO_UNIT, (struct IORequest *)m->req[0], 0);
    if (m->open_rc) return;
    m->device_open = BC_TRUE;
    m->ahib = (struct Library *)m->req[0]->ahir_Std.io_Device;
    {
        struct TagItem t[7];
        t[0].ti_Tag = AHIA_AudioID; t[0].ti_Data = m->mode;
        t[1].ti_Tag = AHIA_MixFreq; t[1].ti_Data = RATE;
        t[2].ti_Tag = AHIA_Channels; t[2].ti_Data = 1;
        t[3].ti_Tag = AHIA_Sounds; t[3].ti_Data = 2;
        t[4].ti_Tag = AHIA_SoundFunc; t[4].ti_Data = (ULONG)&m->hook;
        t[5].ti_Tag = AHIA_UserData; t[5].ti_Data = (ULONG)m;
        t[6].ti_Tag = TAG_DONE;
        m->actrl = ll_AllocAudio(m->ahib, t);
    }
    if (!m->actrl) { m->open_rc = -1; return; }
    {
        int i;
        for (i = 0; i < 2; i++) {
            m->si[i].ahisi_Type = AHIST_S16S;
            m->si[i].ahisi_Address = m->buf[i];
            m->si[i].ahisi_Length = CHUNK;
            if (ll_LoadSound(m->ahib, (ULONG)i, AHIST_DYNAMICSAMPLE, &m->si[i], m->actrl)) { m->open_rc = -2; return; }
        }
    }
}

/* AHI calls this as each sound starts: the other one is refilled from the
 * core (a block of CHUNK frames, in the ring's layout, which on a big-endian
 * CPU is the interleaved 16-bit stereo AHI wants) and queued behind it.
 * It may run in an interrupt: the core takes no locks, the buffers are ours. */
static ULONG ll_sound(__reg("a0") struct Hook *h, __reg("a2") struct AHIAudioCtrl *ac,
                      __reg("a1") struct AHISoundMessage *sm)
{
    bc_mirror *m = (bc_mirror *)h->h_Data;
    int o = 1 - m->next;
    (void)sm;
    bc_mirror_core_take(&m->c, (uint32_t *)(void *)m->buf[o], CHUNK);
    ll_SetSound(m->ahib, 0, (ULONG)o, 0, 0, ac, 0);
    m->next = o;
    return 0;
}

/* silence in both, then play: the hook keeps it going from here */
static void ll_start(bc_mirror *m)
{
    struct TagItem t[2];
    memset(m->buf[0], 0, CHUNK * 4);
    memset(m->buf[1], 0, CHUNK * 4);
    m->next = 0;
    ll_SetFreq(m->ahib, 0, RATE, m->actrl, AHISF_IMM);
    ll_SetVol(m->ahib, 0, 0x10000L, 0x8000L, m->actrl, AHISF_IMM);
    ll_SetSound(m->ahib, 0, 0, 0, 0, m->actrl, AHISF_IMM);
    t[0].ti_Tag = AHIC_Play; t[0].ti_Data = TRUE;
    t[1].ti_Tag = TAG_DONE;
    ll_ControlAudio(m->ahib, m->actrl, t);
    m->playing_ll = BC_TRUE;
}

/* stop (no hook after this), free the audio, close the device: by the task
 * that set it up */
static void ll_stop(bc_mirror *m)
{
    if (m->actrl) {
        struct TagItem t[2];
        t[0].ti_Tag = AHIC_Play; t[0].ti_Data = FALSE;
        t[1].ti_Tag = TAG_DONE;
        if (m->playing_ll) ll_ControlAudio(m->ahib, m->actrl, t);
        ll_FreeAudio(m->ahib, m->actrl);
        m->actrl = NULL;
        m->playing_ll = BC_FALSE;
    }
    if (m->device_open) {
        CloseDevice((struct IORequest *)m->req[0]);
        m->device_open = BC_FALSE;
    }
}

/* the helper for a mode: set up, play until the mirror is closed (Ctrl-C
 * from bc_mirror_close, which sets closing first), take it all down */
static void ll_task(void *arg)
{
    bc_mirror *m = (bc_mirror *)arg;
    /* ll_live was counted up by bc_mirror_open; down in ahi_open_done */
    Forbid();
    m->lltask = FindTask(NULL);
    Permit();
    if (!m->closing) ll_setup(m);
    if (m->open_rc == 0 && m->actrl && !m->closing) {
        ll_start(m);
        m->opening = BC_FALSE;              /* from here a close waits for us */
        while (!m->closing) Wait(SIGBREAKF_CTRL_C);
    }
    ll_stop(m);
    m->ll_gone = BC_TRUE;
}

static void ahi_free(bc_mirror *m);

/* back on the main task: clone request 1, or note why it failed; a mirror
 * closed in the meantime is freed here */
static void ahi_open_done(void *arg)
{
    bc_mirror *m = (bc_mirror *)arg;
    m->opening = BC_FALSE;
    if (m->kind == BC_MIRROR_MODE) {            /* the helper has ended, or (no helper) set it up here */
        if (m->helper && !m->ll_done) ll_live--;
        m->ll_done = BC_TRUE;
        if (m->open_rc != 0) {
            strcpy(mirror_err, m->open_rc == -1 ? "AHI mode not available" : m->open_rc == -2 ?
                   "AHI mode: out of memory" : "ahi.device not available");
            m->failed = BC_TRUE;
        }
        if (m->closing) ahi_free(m);
        return;
    }
    if (m->open_rc == 0) {
        m->device_open = BC_TRUE;
        m->req[1] = (struct AHIRequest *)AllocVec(sizeof(struct AHIRequest), MEMF_PUBLIC);
        if (m->req[1]) CopyMem(m->req[0], m->req[1], sizeof(struct AHIRequest));
        else { strcpy(mirror_err, "out of memory"); m->failed = BC_TRUE; }
    } else {
        strcpy(mirror_err, "AHI unit not available");
        m->failed = BC_TRUE;
    }
    if (m->closing) ahi_free(m);
}

/* two buffers, a port and request 0; ahi.device is then opened on the unit
 * in the background (above). On failure ahi_close tidies whatever got built. */
static bc_bool ahi_open(bc_mirror *m, int unit)
{
    m->buf[0] = (WORD *)AllocVec(CHUNK * 4, MEMF_PUBLIC | MEMF_CLEAR);
    m->buf[1] = (WORD *)AllocVec(CHUNK * 4, MEMF_PUBLIC | MEMF_CLEAR);
    m->port = CreateMsgPort();
    if (!m->buf[0] || !m->buf[1] || !m->port) return BC_FALSE;
    m->req[0] = (struct AHIRequest *)CreateIORequest(m->port, sizeof(struct AHIRequest));
    if (!m->req[0]) return BC_FALSE;
    m->req[0]->ahir_Version = 4;
    m->unit = unit;
    m->hook.h_Entry = (HOOKFUNC)ll_sound;
    m->hook.h_Data = m;
    m->opening = BC_TRUE;
    if (m->kind == BC_MIRROR_MODE) {
        m->helper = BC_TRUE;
        if (bc_offload_run(ll_task, ahi_open_done, m)) { ll_live++; return BC_TRUE; }
        m->helper = BC_FALSE;                   /* no helper: all of it on this task */
        m->opening = BC_FALSE;
        ll_setup(m);
        if (m->open_rc == 0) ll_start(m);
        ahi_open_done(m);
        return !m->failed;
    }
    if (bc_offload_run(ahi_open_work, ahi_open_done, m)) return BC_TRUE;
    m->opening = BC_FALSE;                      /* no helper: open it here after all */
    ahi_open_work(m);
    ahi_open_done(m);
    return !m->failed;
}

/* the double-buffer ping-pong: both idle, start both once the ring holds
 * the target; otherwise refill each request that came back */
static void ahi_poll(bc_mirror *m)
{
    int i;
    if (m->kind == BC_MIRROR_MODE) return;      /* AHI drives it through the hook */
    if (!m->device_open || !m->req[1]) return;  /* still opening, or it failed */
    if (!m->busy[0] && !m->busy[1]) {
        m->link = NULL;
        if (bc_ring_fill(&m->c.ring) < m->c.target) return;
        ahi_send(m, 0);
        ahi_send(m, 1);
        return;
    }
    for (i = 0; i < 2; i++)
        if (m->busy[i] && CheckIO((struct IORequest *)m->req[i])) {
            WaitIO((struct IORequest *)m->req[i]);
            m->busy[i] = BC_FALSE;
            if (m->link == m->req[i]) m->link = NULL;
            if (m->c.started) ahi_send(m, i);   /* ran dry: let both play out, wait again */
        }
}

/* abort what is still in flight, then free in reverse order */
static void ahi_close(bc_mirror *m)
{
    int i;
    if (m->kind == BC_MIRROR_MODE) ll_stop(m);  /* without a helper; with one it is done already */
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
}

/* ------------------------------------------------------------ AmiGUS */

/* top the FIFO up from the ring (interrupt, or the task at the start):
 * the room left in frames, minus a small safety margin of 4 */
static void ag_fill(bc_mirror *m)
{
    LONG room = ((LONG)AG_FIFO_WORDS - (LONG)AG_R16(AG_PLAY_USAGE)) / 2 - 4;
    ULONG k;
    if (room <= 0) return;
    if (room > (LONG)AG_FIFO_FRAMES) room = (LONG)AG_FIFO_FRAMES;
    bc_mirror_core_take(&m->c, m->agtmp, (ULONG)room);
    for (k = 0; k < (ULONG)room; k++)
        AG_W32(AG_PLAY_WRITE, m->agtmp[k]);
}

/* The interrupt handler, on the card's beat: FIFO empty or below the
 * watermark means refill, then acknowledge. Returns 1 when it handled
 * one of those, 0 when neither flag was up. */
/* The handler's data is this slot, not the mirror itself: ag_close empties
 * it before the mirror is freed, so a handler that outlives its removal
 * (another program on the card, a RemoveInterrupt that did not take)
 * finds nothing to touch instead of freed memory. */
typedef struct { bc_mirror *volatile m; } ag_slot_t;
static ag_slot_t ag_slot;

static LONG ag_irq(__reg("a0") APTR data)
{
    bc_mirror *m = ((ag_slot_t *)data)->m;
    UWORD st;
    if (!m) return 0;                                /* closed: not ours any more */
    st = AG_R16(AG_INT_CONTROL) & AG_R16(AG_INT_ENABLE);
    if (!(st & (AG_F_EMPTY | AG_F_WTMK)))
        return 0;
    if (m->playing)
        ag_fill(m);
    AG_W16(AG_INT_CONTROL, AG_F_EMPTY | AG_F_WTMK);      /* clear what was handled */
    return 1;
}

/* playback off, interrupts masked and cleared, FIFO reset: a quiet card */
static void ag_stop_hw(bc_mirror *m)
{
    AG_W16(AG_PLAY_RATE, 0);
    AG_W16(AG_INT_ENABLE, AG_F_EMPTY | AG_F_FULL | AG_F_WTMK);   /* mask */
    AG_W16(AG_INT_CONTROL, AG_F_EMPTY | AG_F_FULL | AG_F_WTMK);  /* clear */
    AG_W16(AG_PLAY_RESET, 0);
}

/* reserve the PCM part and start it: it plays silence until the ring holds
 * the delay, so the card's clock runs all the time */
static bc_bool ag_open(bc_mirror *m)
{
    ULONG e;
    m->ag_lib = OpenLibrary((STRPTR)"amigus.library", 1);
    if (!m->ag_lib) { strcpy(mirror_err, "no amigus.library"); return BC_FALSE; }
    m->ag_card = ag_FindCard(m->ag_lib, NULL);
    if (!m->ag_card) { strcpy(mirror_err, "no AmiGUS card"); return BC_FALSE; }
    m->pcm = (volatile UBYTE *)((struct AmiGUSCard *)m->ag_card)->pcm_base;
    Forbid();
    e = ag_ReserveCard(m->ag_lib, m->ag_card, AG_FLAG_PCM, (APTR)ag_owner);
    Permit();
    if (e) {
        strcpy(mirror_err, (e & 0xFF00) == AG_BUSY ? "AmiGUS in use (AHI?)" : "AmiGUS not available");
        return BC_FALSE;
    }
    m->reserved = BC_TRUE;
    ag_stop_hw(m);
    AG_W16(AG_PLAY_WTMK, AG_WTMK_WORDS);
    ag_slot.m = m;
    if (ag_InstallInterrupt(m->ag_lib, m->ag_card, AG_FLAG_PCM, (APTR)ag_owner, (APTR)ag_irq, &ag_slot)) {
        ag_slot.m = NULL;
        strcpy(mirror_err, "AmiGUS interrupt not available");
        return BC_FALSE;
    }
    m->irq_on = BC_TRUE;
    ag_fill(m);                                       /* the first FIFO full (silence) */
    m->playing = BC_TRUE;
    AG_W16(AG_INT_ENABLE, AG_F_SET | AG_F_EMPTY | AG_F_WTMK);
    AG_W16(AG_PLAY_FORMAT, AG_FMT_S16);
    AG_W16(AG_PLAY_RATE, AG_RATE_44100 | AG_RATE_INTERP | AG_RATE_ON);
    return BC_TRUE;
}

/* stop the card, unhook the interrupt, hand the PCM part back */
static void ag_close(bc_mirror *m)
{
    if (m->reserved) {
        /* quiet the card before the handler lets go of m, in one go: an
         * interrupt in between would find no owner, stay asserted and
         * never let the task run again */
        Disable();
        m->playing = BC_FALSE;
        ag_stop_hw(m);
        if (ag_slot.m == m) ag_slot.m = NULL;
        Enable();
        if (m->irq_on) ag_RemoveInterrupt(m->ag_lib, m->ag_card, AG_FLAG_PCM, (APTR)ag_owner);
        ag_FreeCard(m->ag_lib, m->ag_card, AG_FLAG_PCM, (APTR)ag_owner);
    }
    if (m->ag_lib) CloseLibrary(m->ag_lib);
}

/* ------------------------------------------------------------ ZZ9000AX */

/* Kept on the card, as written but not yet credited: 11 of its 20 ms
 * periods. The card gives credit for a period only once it was played, and
 * it does not start a lease before more than six periods wait (both seen on
 * a real card by midwan, who maintains its firmware): eleven leaves 100 ms
 * for a helper that wakes late. */
#define ZZ_PERIOD  882UL                    /* frames the card takes per 20 ms */
#define ZZ_AHEAD   (11UL * ZZ_PERIOD * 4UL)
#define ZZ_TICK_US 10000UL
#define ZZ_RETRY_TICKS 100UL               /* a second between two requests for a lease */

/* The process: lease a ring, then every 10 ms top it up to ZZ_AHEAD from
 * the core and publish the cursor with a fresh heartbeat. While the card
 * is taken (another program plays, the AHI driver on a Zorro II card) or
 * after it took the lease back, the sound is let go at its own pace and
 * the card is asked again once a second: m->zz_wait says so meanwhile.
 * Only a card that will never do (no library, old firmware, no answer)
 * ends it. bc_mirror_close ends it with Ctrl-F. The lease is given back on
 * every way out: the card does not tie it to the library. */
static void zz_task(void)
{
    bc_mirror *m;
    struct MsgPort *tp;
    struct timerequest *tr;
    bc_bool leased = BC_FALSE;
    ULONG retry = 0;                        /* ticks until the card is asked (again) */
    while ((m = (bc_mirror *)FindTask(NULL)->tc_UserData) == NULL) Delay(1);
    tp = CreateMsgPort();
    tr = tp ? (struct timerequest *)CreateIORequest(tp, sizeof *tr) : NULL;
    if (!tr || OpenDevice((STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)tr, 0)) {
        if (tr) DeleteIORequest((struct IORequest *)tr);
        if (tp) DeleteMsgPort(tp);
        strcpy(mirror_err, "ZZ9000AX: no timer");
        m->failed = BC_TRUE;
        Forbid();
        m->zz_gone = BC_TRUE;
        return;
    }
    while (!m->zz_quit) {
        ULONG got;
        if (!leased && !retry) {
            int rc;
            /* a Break still pending would make the library give up its
             * wait for the card: the request, or later the release */
            SetSignal(0L, SIGBREAKF_CTRL_C);
            rc = bc_zzax_open(&m->zx, m->zz_why, sizeof m->zz_why);
            if (rc == BC_ZZ_LEASE_OK) {
                /* the card starts empty: silence up to the mark it is kept
                 * at, and the core set to what it should hold at that
                 * moment, so the first sound comes out in step */
                uint32_t k;
                memset(m->zztmp, 0, ZZ_PERIOD * 4);
                for (k = 0; k < ZZ_AHEAD / (ZZ_PERIOD * 4) && bc_zzring_room(&m->zx.r) >= ZZ_PERIOD; k++)
                    bc_zzring_write(&m->zx.r, m->zztmp, ZZ_PERIOD);
                bc_zzring_publish(&m->zx.r);
                Forbid();
                bc_mirror_core_resync(&m->c);
                Permit();
                leased = BC_TRUE;
                m->zz_wait = BC_FALSE;
            } else if (rc == BC_ZZ_LEASE_BUSY) {
                m->zz_wait = BC_TRUE;
                retry = ZZ_RETRY_TICKS;
            } else {
                strcpy(mirror_err, m->zz_why);
                m->failed = BC_TRUE;
                break;
            }
        }
        if (leased) {
            uint32_t queued;
            int rc = bc_zzring_poll(&m->zx.r, &queued);
            if (rc < 0) {                   /* taken back: hand in what is left of it, ask again */
                SetSignal(0L, SIGBREAKF_CTRL_C);
                bc_zzax_drop(&m->zx);
                leased = BC_FALSE;
                strcpy(m->zz_why, "ZZ9000AX lease lost");
                m->zz_wait = BC_TRUE;
                retry = ZZ_RETRY_TICKS;
            } else {
                /* whole periods only, as the card takes them */
                while (rc == 0 && queued + ZZ_PERIOD * 4 <= ZZ_AHEAD &&
                       bc_zzring_room(&m->zx.r) >= ZZ_PERIOD) {
                    Forbid();               /* the main task may be changing the offset */
                    bc_mirror_core_take(&m->c, m->zztmp, ZZ_PERIOD);
                    Permit();
                    bc_zzring_write(&m->zx.r, m->zztmp, ZZ_PERIOD);
                    queued += ZZ_PERIOD * 4;
                }
                bc_zzring_publish(&m->zx.r);    /* the heartbeat, also when full */
            }
        } else {
            /* nowhere to play: only the newest sound is kept, as much as
             * the core holds while playing, so the next lease starts in
             * step */
            Forbid();
            bc_mirror_core_resync(&m->c);
            Permit();
            if (retry) retry--;
        }
        tr->tr_node.io_Command = TR_ADDREQUEST;
        tr->tr_time.tv_secs = 0;
        tr->tr_time.tv_micro = ZZ_TICK_US;
        SendIO((struct IORequest *)tr);
        got = Wait((1UL << tp->mp_SigBit) | SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_F);
        if (!CheckIO((struct IORequest *)tr)) AbortIO((struct IORequest *)tr);
        WaitIO((struct IORequest *)tr);
        if ((got & SIGBREAKF_CTRL_C) && !m->zz_quit) {     /* a Break from outside: say so */
            strcpy(mirror_err, "ZZ9000AX: stopped");
            m->failed = BC_TRUE;
            break;
        }
    }
    /* a Break still pending would make the library give up its wait for
     * the card, and the release with it */
    SetSignal(0L, SIGBREAKF_CTRL_C);
    bc_zzax_close(&m->zx);
    CloseDevice((struct IORequest *)tr);
    DeleteIORequest((struct IORequest *)tr);
    DeleteMsgPort(tp);
    Forbid();                               /* gone before the closer frees m */
    m->zz_gone = BC_TRUE;
}

static bc_bool zz_open(bc_mirror *m)
{
    m->zz_gone = BC_FALSE;
    Forbid();
    m->zztask = CreateNewProcTags(NP_Entry, (ULONG)zz_task, NP_Name, (ULONG)"BoingCast ZZ9000AX",
                                  NP_Priority, 10, NP_StackSize, 32768, TAG_DONE);
    if (m->zztask) m->zztask->pr_Task.tc_UserData = m;    /* the process waits for this */
    Permit();
    if (!m->zztask) { strcpy(mirror_err, "out of memory"); return BC_FALSE; }
    return BC_TRUE;
}

static void zz_close(bc_mirror *m)
{
    if (!m->zztask) return;
    Forbid();
    m->zz_quit = BC_TRUE;
    if (!m->zz_gone) Signal(&m->zztask->pr_Task, SIGBREAKF_CTRL_F);    /* not Ctrl-C: see zz_task's way out */
    Permit();
    while (!m->zz_gone) Delay(1);
    m->zztask = NULL;
}

/* ------------------------------------------------------------ common */

/* allocate the ring (about 6 s), set the core up with what the chosen
 * output buffers downstream, then bring the hardware up */
bc_mirror *bc_mirror_open(int output, ULONG mode, bc_bool sync, int offset_ms)
{
    bc_mirror *m = (bc_mirror *)AllocVec(sizeof *m, MEMF_PUBLIC | MEMF_CLEAR);
    bc_bool ok;
    mirror_err[0] = 0;
    if (!m) { strcpy(mirror_err, "out of memory"); return NULL; }
    m->store = (uint32_t *)AllocVec(RING * 4, MEMF_PUBLIC | MEMF_CLEAR);
    if (!m->store) { strcpy(mirror_err, "out of memory"); FreeVec(m); return NULL; }
    m->kind = output;
    m->mode = mode;
    if (m->kind == BC_MIRROR_AMIGUS)   /* the FIFO holds between the watermark and full */
        bc_mirror_core_init(&m->c, m->store, RING, sync, offset_ms,
                            (AG_FIFO_FRAMES + AG_WTMK_WORDS / 2) / 2, 512);
    else if (m->kind == BC_MIRROR_ZZ9000)  /* what waits on the card for its credit, half a period less */
        bc_mirror_core_init(&m->c, m->store, RING, sync, offset_ms,
                            ZZ_AHEAD / 4 - ZZ_PERIOD / 2, 2 * ZZ_PERIOD);
    else if (m->kind == BC_MIRROR_MODE)  /* one sound playing, one queued, and AHI's mixing buffer */
        bc_mirror_core_init(&m->c, m->store, RING, sync, offset_ms, CHUNK * 2, CHUNK);
    else                               /* one request playing, one queued */
        bc_mirror_core_init(&m->c, m->store, RING, sync, offset_ms, CHUNK * 3 / 2, CHUNK);
    ok = m->kind == BC_MIRROR_AMIGUS ? ag_open(m) : m->kind == BC_MIRROR_ZZ9000 ? zz_open(m) : ahi_open(m, output);
    if (!ok) {
        if (!mirror_err[0]) strcpy(mirror_err, "out of memory");
        bc_mirror_close(m);
        return NULL;
    }
    return m;
}

void bc_mirror_set_offset(bc_mirror *m, int offset_ms)
{
    if (!m) return;
    if (m->kind >= BC_MIRROR_AMIGUS) Disable();     /* an interrupt or AHI's hook takes from the same core */
    bc_mirror_core_set_offset(&m->c, offset_ms);
    if (m->kind >= BC_MIRROR_AMIGUS) Enable();
}

bc_ring *bc_mirror_ring(bc_mirror *m) { return &m->c.ring; }

ULONG bc_mirror_signal(bc_mirror *m)
{
    return m && m->kind < BC_MIRROR_AMIGUS ? 1UL << m->port->mp_SigBit : 0;
}

void bc_mirror_poll(bc_mirror *m)
{
    if (m && m->kind != BC_MIRROR_AMIGUS && m->kind != BC_MIRROR_ZZ9000)
        ahi_poll(m);                    /* the AmiGUS runs on its interrupt, the ZZ9000AX in its process */
}

void bc_mirror_stats(const bc_mirror *m, ULONG *dropped, ULONG *repeated, ULONG *underruns)
{
    *dropped = m->c.dropped;
    *repeated = m->c.repeated;
    *underruns = m->c.underruns;
}

/* the AHI side and the mirror itself, gone */
static void ahi_free(bc_mirror *m)
{
    ahi_close(m);
    if (m->store) FreeVec(m->store);
    FreeVec(m);
}

bc_bool bc_mirror_failed(const bc_mirror *m) { return m && m->failed; }
const char *bc_mirror_waiting(const bc_mirror *m) { return m && m->zz_wait ? m->zz_why : ""; }

bc_bool bc_mirror_busy(void) { return ll_live > 0; }

void bc_mirror_close(bc_mirror *m)
{
    if (!m) return;
    if (m->kind == BC_MIRROR_MODE && m->helper && !m->ll_done) {
        /* the helper takes it down and its done call frees it. Once it
         * plays we wait for that (a moment), so that the mode is free
         * again for whoever opens it next; while it still sets up (a
         * driver's requester may be open) we do not. */
        bc_bool wait;
        Forbid();
        m->closing = BC_TRUE;
        wait = !m->opening;
        if (!m->ll_gone && m->lltask) Signal(m->lltask, SIGBREAKF_CTRL_C);
        Permit();
        if (wait) while (!m->ll_gone) Delay(1);
        return;
    }
    if (m->kind != BC_MIRROR_AMIGUS && m->kind != BC_MIRROR_ZZ9000) {
        if (m->opening) m->closing = BC_TRUE;   /* the helper is still in OpenDevice: freed when it is back */
        else ahi_free(m);
        return;
    }
    if (m->kind == BC_MIRROR_ZZ9000) zz_close(m);
    else ag_close(m);
    if (m->store) FreeVec(m->store);
    FreeVec(m);
}

/* ahi_stress.c - an AHI program that will not sit still, for boingcast.audio
 * (or any other driver) on an Amiga or in an emulator:
 *
 *   ahi_stress [seconds per phase] [audio mode id in hex]
 *
 * It plays a tone on four channels through AHI's own interface and changes
 * frequency, volume and sound as fast as it can: AHI wraps each change in
 * the driver's AHIsub_Disable/Enable. First at normal priority, then above
 * the driver's own process, then with the mixer started and stopped, then
 * with the audio control freed and allocated over and over. A line after
 * every phase; "ahi_stress: ok" at the end. A driver that deadlocks in
 * Disable stops the lines.
 *
 * Build: vc +aos68k -c99 -O1 -cpu=68020 -I<NDK> -I<AHI>/include/C
 *        -o ahi_stress tests/amiga/ahi_stress.c -lamiga */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <devices/ahi.h>
#include <proto/exec.h>
#include <proto/dos.h>

size_t __stack = 32768;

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

#define CHANNELS 4
#define LEN 4096

static struct Library *ahib;
static WORD *wave;
static ULONG mode = 0x0B0C0001UL;       /* BoingCast: 44.1 kHz 16 bit stereo */

static ULONG ticks(void)
{
    struct DateStamp d;
    DateStamp(&d);
    return (ULONG)d.ds_Minute * 3000UL + (ULONG)d.ds_Tick;
}

static struct AHIAudioCtrl *alloc(void)
{
    struct TagItem t[5];
    struct AHISampleInfo si;
    struct AHIAudioCtrl *c;
    t[0].ti_Tag = AHIA_AudioID;  t[0].ti_Data = mode;
    t[1].ti_Tag = AHIA_MixFreq;  t[1].ti_Data = 44100;
    t[2].ti_Tag = AHIA_Channels; t[2].ti_Data = CHANNELS;
    t[3].ti_Tag = AHIA_Sounds;   t[3].ti_Data = 1;
    t[4].ti_Tag = TAG_DONE;      t[4].ti_Data = 0;
    c = ll_AllocAudio(ahib, t);
    if (!c) return NULL;
    si.ahisi_Type = AHIST_M16S;
    si.ahisi_Address = wave;
    si.ahisi_Length = LEN;
    if (ll_LoadSound(ahib, 0, AHIST_SAMPLE, &si, c)) {
        ll_FreeAudio(ahib, c);
        return NULL;
    }
    return c;
}

static ULONG play(struct AHIAudioCtrl *c, BOOL on)
{
    struct TagItem t[2];
    t[0].ti_Tag = AHIC_Play; t[0].ti_Data = on;
    t[1].ti_Tag = TAG_DONE;  t[1].ti_Data = 0;
    return ll_ControlAudio(ahib, c, t);
}

/* change everything on every channel for `secs` seconds (once at least); a
 * breath for the rest of the system every `breath` rounds */
static ULONG hammer(struct AHIAudioCtrl *c, ULONG secs, ULONG breath)
{
    ULONG end = ticks() + secs * 50, n = 0, ch;
    do {
        for (ch = 0; ch < CHANNELS; ch++) {
            ll_SetFreq(ahib, ch, 8000 + (n * 37 + ch * 911) % 30000, c, AHISF_IMM);
            ll_SetVol(ahib, ch, (LONG)(0x2000 + (n * 131) % 0x6000), (LONG)((n * 577 + ch * 0x4000) % 0x10000), c, AHISF_IMM);
            ll_SetSound(ahib, ch, 0, 0, 0, c, (n & 1) ? AHISF_IMM : 0);
        }
        n++;
        if (breath && n % breath == 0) Delay(1);
    } while (ticks() < end);
    return n;
}

int main(int argc, char **argv)
{
    struct MsgPort *port;
    struct AHIRequest *req;
    struct AHIAudioCtrl *c;
    ULONG secs = 5, n;
    LONG oldpri;
    int i, rc = 20;

    if (argc > 1) secs = strtoul(argv[1], NULL, 10);
    if (argc > 2) mode = strtoul(argv[2], NULL, 16);
    if (!secs) secs = 1;
    wave = (WORD *)AllocVec(LEN * 2, MEMF_PUBLIC);
    port = CreateMsgPort();
    req = port ? (struct AHIRequest *)CreateIORequest(port, sizeof *req) : NULL;
    if (!wave || !req) { printf("ahi_stress: out of memory\n"); return 20; }
    for (i = 0; i < LEN; i++)               /* a triangle, 64 samples long, quiet */
        wave[i] = (WORD)(((i & 63) < 32 ? (i & 63) : 63 - (i & 63)) * 256 - 4096);
    req->ahir_Version = 4;
    if (OpenDevice((STRPTR)AHINAME, AHI_NO_UNIT, (struct IORequest *)req, 0)) {
        printf("ahi_stress: no ahi.device\n");
        goto out;
    }
    ahib = (struct Library *)req->ahir_Std.io_Device;
    printf("ahi_stress: mode %08lx, %lu s per phase\n", mode, secs);
    fflush(stdout);
    c = alloc();
    if (!c) { printf("ahi_stress: the mode would not open\n"); goto close; }
    if (play(c, TRUE)) { printf("ahi_stress: the mixer would not start\n"); ll_FreeAudio(ahib, c); goto close; }

    n = hammer(c, secs, 16);
    printf("phase 1 ok: %lu rounds at priority 0\n", n); fflush(stdout);

    oldpri = SetTaskPri(FindTask(NULL), 20);
    n = hammer(c, secs, 4);
    SetTaskPri(FindTask(NULL), oldpri);
    printf("phase 2 ok: %lu rounds at priority 20\n", n); fflush(stdout);

    for (i = 0; i < 50; i++) {
        play(c, FALSE);
        hammer(c, 0, 0);
        if (play(c, TRUE)) { printf("ahi_stress: restart %d failed\n", i); ll_FreeAudio(ahib, c); goto close; }
        ll_SetVol(ahib, 0, 0x8000L, 0x8000L, c, AHISF_IMM);
        Delay(2);
    }
    printf("phase 3 ok: 50 stops and starts\n"); fflush(stdout);

    for (i = 0; i < 20; i++) {
        play(c, FALSE);
        ll_FreeAudio(ahib, c);
        c = alloc();
        if (!c || play(c, TRUE)) { printf("ahi_stress: reopen %d failed\n", i); if (c) ll_FreeAudio(ahib, c); goto close; }
        hammer(c, 0, 0);
        ll_SetFreq(ahib, 1, 22050, c, AHISF_IMM);
        Delay(3);
    }
    printf("phase 4 ok: 20 times freed and allocated\n"); fflush(stdout);

    n = hammer(c, 1, 1);
    play(c, FALSE);
    ll_FreeAudio(ahib, c);
    printf("ahi_stress: ok\n");
    rc = 0;
close:
    CloseDevice((struct IORequest *)req);
out:
    if (req) DeleteIORequest((struct IORequest *)req);
    if (port) DeleteMsgPort(port);
    if (wave) FreeVec(wave);
    return rc;
}

/* bc_cx.c - BoingCast as a commodity: broker (Exchange: show, hide,
 * enable, disable, quit), hotkey, and the ARexx port BOINGCAST.
 *
 * ARexx commands (result in RESULT when OPTIONS RESULTS is on):
 *   LIST                  receivers found on the network, one per line
 *   CONNECT <name|addr>   pair if needed and start streaming
 *   PLAY <file.wav>       stream a WAV (44.1 kHz, 16 bit) to the receiver
 *   PIN <code>            the code an Apple TV shows
 *   STOP                  stop streaming
 *   VOLUME <0..100>       volume; without a number: the current one
 *   STATUS                idle / connecting to X / streaming to X ...
 *   QUIT                  end BoingCast
 * Until the title-bar button and popup exist (M6), the hotkey shows the
 * state in a requester. The engine and its buffers exist only while a
 * receiver is connected. */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/ports.h>
#include <dos/dos.h>
#include <libraries/commodities.h>
#include <rexx/storage.h>
#include <rexx/rxslib.h>
#include <intuition/intuition.h>
#include <workbench/startup.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/commodities.h>
#include <proto/rexxsyslib.h>
#include <proto/intuition.h>
#include <proto/icon.h>
#include <clib/alib_protos.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "../engine/bc_engine.h"
#include "bc_cx.h"

struct Library *CxBase;
struct Library *IconBase;
struct RxsLib *RexxSysBase;
struct IntuitionBase *IntuitionBase;

#define EVT_POPKEY 1
#define PORT_NAME "BOINGCAST"

typedef struct cx {
    bc_host *h;
    bc_engine *eng;
    struct MsgPort *cxport, *rexx;
    CxObj *broker;
    bc_bool enabled, quit, want_pin;
    char status[160], last_error[200];
    bc_mdns_receiver rs[16];
    int nrs;
    char result[1024];
} cx;

static void on_pin(void *c) { ((cx *)c)->want_pin = BC_TRUE; }
static void on_failed(void *c, bc_error e, const char *d)
{
    cx *x = (cx *)c;
    (void)e;
    strncpy(x->last_error, d ? d : "", sizeof x->last_error - 1);
}

static int ieq(const char *a, const char *b)
{
    while (*a && *b) {
        char p = *a++, q = *b++;
        if (p >= 'a' && p <= 'z') p = (char)(p - 32);
        if (q >= 'a' && q <= 'z') q = (char)(q - 32);
        if (p != q) return 0;
    }
    return *a == *b;
}

static bc_bool engine_up(cx *x)
{
    bc_engine_events ev;
    if (x->eng) return BC_TRUE;
    memset(&ev, 0, sizeof ev);
    ev.ctx = x;
    ev.pin_wanted = on_pin;
    ev.failed = on_failed;
    x->eng = bc_engine_open(x->h, &ev);
    return x->eng != NULL;
}

static void engine_down(cx *x)
{
    if (x->eng) {
        bc_engine_close(x->eng);
        x->eng = NULL;
    }
}

static int do_list(cx *x)
{
    char how[48];
    size_t n = 0;
    int i;
    if (!engine_up(x)) return 20;
    x->nrs = bc_engine_browse(x->eng, NULL, x->rs, 16, how, sizeof how);
    if (x->nrs < 0) { x->nrs = 0; return 20; }
    x->result[0] = 0;
    for (i = 0; i < x->nrs; i++) {
        size_t l = strlen(x->rs[i].name);
        if (n + l + 2 >= sizeof x->result) break;
        if (n) x->result[n++] = '\n';
        memcpy(x->result + n, x->rs[i].name, l);
        n += l;
        x->result[n] = 0;
    }
    if (bc_engine_state_of(x->eng) == BC_ENG_IDLE) engine_down(x);
    return 0;
}

static int do_connect(cx *x, const char *who)
{
    bc_receiver r;
    int i;
    memset(&r, 0, sizeof r);
    if (!engine_up(x)) return 20;
    for (i = 0; i < x->nrs; i++)
        if (ieq(x->rs[i].name, who)) break;
    if (i == x->nrs) {
        char how[48];
        x->nrs = bc_engine_browse(x->eng, NULL, x->rs, 16, how, sizeof how);
        if (x->nrs < 0) x->nrs = 0;
        for (i = 0; i < x->nrs; i++)
            if (ieq(x->rs[i].name, who)) break;
    }
    r.name = who;
    if (i < x->nrs && x->rs[i].ip) {
        r.addr = x->rs[i].ip;
        r.port = bc_mdns_receiver_port(&x->rs[i]);
        r.auth = x->rs[i].auth;
        r.airplay2 = x->rs[i].airplay2 && x->rs[i].auth != BC_AUTH_PASSWORD;
    } else if (bc_host_resolve(x->h, who, &r.addr) == 0) {
        r.port = 7000;
        r.auth = BC_AUTH_TRANSIENT;
        r.airplay2 = BC_TRUE;
    } else {
        strcpy(x->last_error, "no such receiver");
        return 10;
    }
    x->last_error[0] = 0;
    bc_engine_connect(x->eng, &r);
    return 0;
}

/* One ARexx command. Returns the rc; x->result holds a result string. */
static int command(cx *x, char *line)
{
    char *arg;
    x->result[0] = 0;
    while (*line == ' ') line++;
    arg = line;
    while (*arg && *arg != ' ') arg++;
    if (*arg) *arg++ = 0;
    while (*arg == ' ') arg++;
    if (*arg == '"') {                  /* strip one pair of quotes */
        char *e = strrchr(++arg, '"');
        if (e) *e = 0;
    }
    if (ieq(line, "LIST")) return do_list(x);
    if (ieq(line, "CONNECT")) return *arg ? do_connect(x, arg) : 10;
    if (ieq(line, "PLAY")) {
        const char *err = NULL;
        if (!x->eng || bc_engine_state_of(x->eng) == BC_ENG_IDLE) { strcpy(x->result, "not connected"); return 10; }
        if (bc_engine_play_wav(x->eng, arg, &err)) { strncpy(x->result, err, sizeof x->result - 1); return 10; }
        return 0;
    }
    if (ieq(line, "PIN")) {
        if (!x->eng || !*arg) return 10;
        bc_engine_submit_pin(x->eng, arg);
        return 0;
    }
    if (ieq(line, "STOP")) {
        if (x->eng) bc_engine_stop(x->eng);
        engine_down(x);
        return 0;
    }
    if (ieq(line, "VOLUME")) {
        if (!*arg) {
            sprintf(x->result, "%d", x->eng ? bc_engine_volume(x->eng) : 100);
            return 0;
        }
        if (!x->eng) return 10;
        bc_engine_set_volume(x->eng, atoi(arg));
        return 0;
    }
    if (ieq(line, "STATUS")) {
        if (x->eng) bc_engine_status(x->eng, x->result, sizeof x->result);
        else strcpy(x->result, "idle");
        if (x->last_error[0] && strlen(x->result) + strlen(x->last_error) + 3 < sizeof x->result) {
            strcat(x->result, ": ");
            strcat(x->result, x->last_error);
        }
        return 0;
    }
    if (ieq(line, "QUIT")) { x->quit = BC_TRUE; return 0; }
    return 10;
}

static void handle_rexx(cx *x)
{
    struct RexxMsg *rm;
    while ((rm = (struct RexxMsg *)GetMsg(x->rexx)) != NULL) {
        char line[512];
        int rc = 20;
        if (IsRexxMsg(rm) && rm->rm_Args[0]) {
            strncpy(line, (const char *)rm->rm_Args[0], sizeof line - 1);
            line[sizeof line - 1] = 0;
            rc = command(x, line);
        }
        rm->rm_Result1 = rc;
        rm->rm_Result2 = 0;
        if (rc == 0 && (rm->rm_Action & RXFF_RESULT) && x->result[0])
            rm->rm_Result2 = (LONG)CreateArgstring((STRPTR)x->result, (ULONG)strlen(x->result));
        ReplyMsg((struct Message *)rm);
    }
}

static void show(cx *x)
{
    struct EasyStruct es;
    char text[400];
    LONG b;
    if (x->eng) bc_engine_status(x->eng, x->status, sizeof x->status);
    else strcpy(x->status, "idle");
    sprintf(text, "BoingCast: %s%s%s\n\nARexx port BOINGCAST: LIST, CONNECT, PLAY,\nSTOP, VOLUME, STATUS, QUIT",
            x->status, x->last_error[0] ? "\n" : "", x->last_error);
    es.es_StructSize = sizeof es;
    es.es_Flags = 0;
    es.es_Title = (STRPTR)"BoingCast";
    es.es_TextFormat = (STRPTR)text;
    es.es_GadgetFormat = (STRPTR)(x->eng ? "OK|Stop" : "OK");
    b = EasyRequestArgs(NULL, &es, NULL, NULL);
    if (b == 0 && x->eng) {
        bc_engine_stop(x->eng);
        engine_down(x);
    }
}

static void handle_cx(cx *x)
{
    CxMsg *m;
    while ((m = (CxMsg *)GetMsg(x->cxport)) != NULL) {
        ULONG type = CxMsgType(m), id = (ULONG)CxMsgID(m);
        ReplyMsg((struct Message *)m);
        if (type == CXM_IEVENT && id == EVT_POPKEY) {
            show(x);
        } else if (type == CXM_COMMAND) {
            switch (id) {
            case CXCMD_DISABLE: ActivateCxObj(x->broker, 0); x->enabled = BC_FALSE;
                if (x->eng) { bc_engine_stop(x->eng); engine_down(x); } break;
            case CXCMD_ENABLE: ActivateCxObj(x->broker, 1); x->enabled = BC_TRUE; break;
            case CXCMD_KILL: x->quit = BC_TRUE; break;
            case CXCMD_APPEAR: case CXCMD_UNIQUE: show(x); break;
            default: break;
            }
        }
    }
}

int bc_cx_run(int argc, char **argv)
{
    static cx x;
    struct NewBroker nb;
    char err[128];
    STRPTR *tt;
    CxObj *hk;
    LONG pri;
    const char *popkey;
    int rc = 0;

    memset(&x, 0, sizeof x);
    CxBase = OpenLibrary("commodities.library", 37);
    IconBase = OpenLibrary("icon.library", 37);
    RexxSysBase = (struct RxsLib *)OpenLibrary("rexxsyslib.library", 36);
    IntuitionBase = (struct IntuitionBase *)OpenLibrary("intuition.library", 37);
    if (!CxBase || !IconBase || !RexxSysBase || !IntuitionBase) { rc = 20; goto out; }

    tt = (STRPTR *)ArgArrayInit(argc, (CONST_STRPTR *)argv);
    pri = ArgInt((CONST_STRPTR *)tt, (STRPTR)"CX_PRIORITY", 0);
    popkey = (const char *)ArgString((CONST_STRPTR *)tt, (STRPTR)"CX_POPKEY", (STRPTR)"ctrl alt b");

    x.cxport = CreateMsgPort();
    if (!x.cxport) { rc = 20; goto out_args; }
    nb.nb_Version = NB_VERSION;
    nb.nb_Name = (STRPTR)"BoingCast";
    nb.nb_Title = (STRPTR)"BoingCast";
    nb.nb_Descr = (STRPTR)"Sends the sound to AirPlay receivers";
    nb.nb_Unique = NBU_UNIQUE | NBU_NOTIFY;
    nb.nb_Flags = COF_SHOW_HIDE;
    nb.nb_Pri = (BYTE)pri;
    nb.nb_Port = x.cxport;
    nb.nb_ReservedChannel = 0;
    x.broker = CxBroker(&nb, NULL);
    if (!x.broker) { rc = 5; goto out_args; }          /* already running: it was told (NOTIFY) */
    hk = HotKey((STRPTR)popkey, x.cxport, EVT_POPKEY);
    if (hk) AttachCxObj(x.broker, hk);
    ActivateCxObj(x.broker, 1);
    x.enabled = BC_TRUE;

    Forbid();
    if (!FindPort((STRPTR)PORT_NAME)) {
        x.rexx = CreateMsgPort();
        if (x.rexx) {
            x.rexx->mp_Node.ln_Name = (char *)PORT_NAME;
            x.rexx->mp_Node.ln_Pri = 0;
            AddPort(x.rexx);
        }
    }
    Permit();

    x.h = bc_host_open(err, sizeof err);
    if (!x.h) {
        struct EasyStruct es;
        es.es_StructSize = sizeof es;
        es.es_Flags = 0;
        es.es_Title = (STRPTR)"BoingCast";
        es.es_TextFormat = (STRPTR)"%s";
        es.es_GadgetFormat = (STRPTR)"OK";
        EasyRequest(NULL, &es, NULL, (APTR)err);
        rc = 20;
        goto out_ports;
    }
    bc_host_set_wait_signals(x.h, (1UL << x.cxport->mp_SigBit) |
                             (x.rexx ? (1UL << x.rexx->mp_SigBit) : 0));

    while (!x.quit) {
        if (x.eng) {
            if (bc_engine_poll(x.eng, 20000)) break;
        } else if (bc_host_poll(x.h, 500000)) {
            break;
        }
        bc_host_signals(x.h);
        handle_cx(&x);
        if (x.rexx) handle_rexx(&x);
        if (x.want_pin) {                 /* until the GUI requester (M6) */
            x.want_pin = BC_FALSE;
            strcpy(x.last_error, "the receiver shows a code: send PIN <code> over ARexx");
        }
        if (x.eng && bc_engine_state_of(x.eng) == BC_ENG_FAILED) {
            bc_engine_stop(x.eng);
            engine_down(&x);
        }
    }
    engine_down(&x);
    bc_host_close(x.h);
out_ports:
    if (x.rexx) {
        struct Message *m;
        RemPort(x.rexx);
        while ((m = GetMsg(x.rexx)) != NULL) {
            ((struct RexxMsg *)m)->rm_Result1 = 20;
            ReplyMsg(m);
        }
        DeleteMsgPort(x.rexx);
    }
    if (x.broker) DeleteCxObjAll(x.broker);
    if (x.cxport) {
        struct Message *m;
        while ((m = GetMsg(x.cxport)) != NULL) ReplyMsg(m);
        DeleteMsgPort(x.cxport);
    }
out_args:
    ArgArrayDone();
out:
    if (IntuitionBase) CloseLibrary((struct Library *)IntuitionBase);
    if (RexxSysBase) CloseLibrary((struct Library *)RexxSysBase);
    if (IconBase) CloseLibrary(IconBase);
    if (CxBase) CloseLibrary(CxBase);
    return rc;
}

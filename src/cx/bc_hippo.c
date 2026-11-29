/* bc_hippo.c - HippoPlayer's module name over ARexx. See bc_hippo.h.
 *
 * Port name and commands from HippoPlayer's own source (puu016.s at
 * github.com/koobo/HippoPlayer: createrexxport, rexxmessage): the port is
 * HIPPOPLAYER, "GET PLAY" answers 1 while it plays and 0 otherwise, "GET
 * NAME" answers the module name. It leaves rm_Result1 as we sent it (0) and
 * puts an argstring into rm_Result2.
 * (That rexxmessage also clears two longs of HippoPlayer's own variables,
 * rm_Result1(a5) and rm_Result2(a5), with every command from anyone: its
 * diskfont and powerpacker library bases, which it tests before use.) */
#include <exec/memory.h>
#include <exec/ports.h>
#include <dos/dos.h>
#include <rexx/storage.h>
#include <rexx/rxslib.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/rexxsyslib.h>
#include <string.h>
#include <stdlib.h>

#include "bc_hippo.h"
#include "../core/bc_title.h"

#define HIPPO_PORT "HIPPOPLAYER"
#define WAIT_US 2000000UL               /* an answer later than this is not used */

/* what the message that is out asks for */
enum { ASK_NONE, ASK_PLAY, ASK_NAME, ASK_LATE };

static struct MsgPort *port;
static struct RexxMsg *msg;             /* one message, out while stage is not ASK_NONE */
static int stage;
static uint64_t asked;
static char name[BC_TITLE_MAX];

/* Put one command to HippoPlayer; the port is looked up and used under one
 * Forbid, so it cannot go away in between. */
static BOOL send(const char *cmd)
{
    struct MsgPort *p;
    BOOL ok = FALSE;
    msg->rm_Args[0] = (STRPTR)CreateArgstring((STRPTR)cmd, (ULONG)strlen(cmd));
    if (!msg->rm_Args[0]) return FALSE;
    msg->rm_Action = RXCOMM | RXFF_RESULT;
    msg->rm_Result1 = msg->rm_Result2 = 0;
    Forbid();
    p = FindPort((STRPTR)HIPPO_PORT);
    if (p) {
        PutMsg(p, (struct Message *)msg);
        ok = TRUE;
    }
    Permit();
    if (!ok) {
        DeleteArgstring((UBYTE *)msg->rm_Args[0]);
        msg->rm_Args[0] = NULL;
    }
    return ok;
}

/* The message is back: its answer (tidied up), both strings freed. */
static BOOL answer(char *out, size_t cap)
{
    BOOL ok = FALSE;
    out[0] = 0;
    if (msg->rm_Result1 == 0 && msg->rm_Result2) {
        bc_title_clean(out, cap, (const char *)msg->rm_Result2);
        DeleteArgstring((UBYTE *)msg->rm_Result2);
        ok = TRUE;
    }
    msg->rm_Result2 = 0;
    if (msg->rm_Args[0]) DeleteArgstring((UBYTE *)msg->rm_Args[0]);
    msg->rm_Args[0] = NULL;
    return ok;
}

void bc_hippo_ask(uint64_t now_us)
{
    bc_hippo_poll(now_us);              /* an old answer may have come back */
    name[0] = 0;
    if (stage != ASK_NONE) {            /* one is out: its answer will do, if it is not late */
        if (stage != ASK_LATE) asked = now_us;
        return;
    }
    if (!port) port = CreateMsgPort();
    /* no extension and no host address: a message left behind at the end
     * must not point into this program */
    if (port && !msg) msg = CreateRexxMsg(port, NULL, NULL);
    if (!msg) return;
    asked = now_us;
    if (send("GET PLAY")) stage = ASK_PLAY;
}

ULONG bc_hippo_signal(void) { return port ? 1UL << port->mp_SigBit : 0; }

BOOL bc_hippo_poll(uint64_t now_us)
{
    char a[BC_TITLE_MAX];
    int was = stage;
    BOOL ok;
    if (stage == ASK_NONE) return FALSE;
    if (stage != ASK_LATE && now_us - asked > WAIT_US) was = stage = ASK_LATE;
    if (!GetMsg(port)) return FALSE;
    stage = ASK_NONE;
    ok = answer(a, sizeof a);
    if (!ok) return FALSE;
    if (was == ASK_PLAY) {
        if (atoi(a) && send("GET NAME")) stage = ASK_NAME;
        return FALSE;
    }
    if (was != ASK_NAME) return FALSE;
    strcpy(name, a);
    return TRUE;
}

const char *bc_hippo_name(void) { return name; }

BOOL bc_hippo_exit(void)
{
    char a[BC_TITLE_MAX];
    int i;
    if (!port) return TRUE;
    for (i = 0; stage != ASK_NONE && i < 10; i++) {    /* a second, no more */
        if (GetMsg(port)) {
            answer(a, sizeof a);
            stage = ASK_NONE;
        } else {
            Delay(5);
        }
    }
    if (stage != ASK_NONE) {            /* the reply must find the port, and signal nobody */
        Forbid();
        if (!GetMsg(port)) {
            port->mp_Flags = PA_IGNORE;
            port->mp_SigTask = NULL;
            Permit();
            return FALSE;
        }
        Permit();
        answer(a, sizeof a);
        stage = ASK_NONE;
    }
    if (msg) DeleteRexxMsg(msg);
    DeleteMsgPort(port);
    msg = NULL;
    port = NULL;
    return TRUE;
}

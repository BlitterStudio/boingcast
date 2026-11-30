/* bc_offload.c - run a call that may block in a small process of its own.
 * See bc_offload.h. The same trick as the file requester: the helper
 * posts its message under Forbid, so the main task sees it only once the
 * helper is gone and its stack can no longer be touched. */
#include <exec/memory.h>
#include <dos/dostags.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include "bc_offload.h"

typedef struct {
    struct Message m;
    void (*work)(void *);
    void (*done)(void *);
    void *arg;
} job;

static struct MsgPort *port;
static int pending;

BOOL bc_offload_init(void)
{
    if (!port) port = CreateMsgPort();
    return port != NULL;
}

ULONG bc_offload_signal(void) { return port ? 1UL << port->mp_SigBit : 0; }

int bc_offload_pending(void) { return pending; }

/* the helper: the job sits in its tc_UserData, set before it could run */
static void helper(void)
{
    job *j = (job *)FindTask(NULL)->tc_UserData;
    j->work(j->arg);
    Forbid();                   /* gone before the main task looks */
    PutMsg(port, &j->m);
}

BOOL bc_offload_run(void (*work)(void *), void (*done)(void *), void *arg)
{
    job *j;
    struct Process *p;
    if (!port) return FALSE;
    j = (job *)AllocVec(sizeof *j, MEMF_PUBLIC | MEMF_CLEAR);
    if (!j) return FALSE;
    j->m.mn_Length = sizeof *j;
    j->work = work;
    j->done = done;
    j->arg = arg;
    Forbid();                   /* the helper must not start before it has its job */
    p = CreateNewProcTags(NP_Entry, (ULONG)helper, NP_Name, (ULONG)"BoingCast helper",
                          NP_StackSize, 32768, TAG_DONE);
    if (p) p->pr_Task.tc_UserData = j;
    Permit();
    if (!p) { FreeVec(j); return FALSE; }
    pending++;
    return TRUE;
}

void bc_offload_poll(void)
{
    job *j;
    if (!port) return;
    while ((j = (job *)GetMsg(port)) != NULL) {
        pending--;
        if (j->done) j->done(j->arg);
        FreeVec(j);
    }
}

void bc_offload_exit(void)
{
    if (!port) return;
    while (pending > 0) {
        WaitPort(port);
        bc_offload_poll();
    }
    DeleteMsgPort(port);
    port = NULL;
}

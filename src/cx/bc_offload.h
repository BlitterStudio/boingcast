/* bc_offload.h - run a call that may block in a small process of its own.
 * A sound driver may put up a requester inside OpenDevice or a database
 * query ("AmiGUS.audio: Error 257"), and it stays there until someone
 * clicks. On the commodity's own task that would freeze the stream; on a
 * helper process only the helper waits. */
#ifndef BC_OFFLOAD_H
#define BC_OFFLOAD_H

#include <exec/types.h>

/* Once at start: the port finished calls come back to. */
BOOL bc_offload_init(void);
/* The signal to wait for in the main loop (0 before init). */
ULONG bc_offload_signal(void);
/* Run work(arg) in a new process; done(arg) then runs on the main task,
 * from bc_offload_poll. FALSE if no process could be started (neither
 * function runs then). */
BOOL bc_offload_run(void (*work)(void *), void (*done)(void *), void *arg);
/* Collect finished calls and run their done(). Call after every Wait. */
void bc_offload_poll(void);
/* How many calls are still out. */
int bc_offload_pending(void);
/* At the end: wait for every call (their code lives in this program), then
 * free the port. */
void bc_offload_exit(void);

#endif

/* bc_hippo.h - what is HippoPlayer playing? Asked over its ARexx port,
 * never waited for: the main loop picks the answer up when it comes. */
#ifndef BC_HIPPO_H
#define BC_HIPPO_H

#include <exec/types.h>
#include "../core/bc_types.h"

/* Forget the old name and ask for the new one, if HippoPlayer runs (and no
 * earlier message is still with it). */
void bc_hippo_ask(uint64_t now_us);
/* The signal to wait for in the main loop (0 before the first ask). */
ULONG bc_hippo_signal(void);
/* Take an answer; TRUE when the name has changed. */
BOOL bc_hippo_poll(uint64_t now_us);
/* The module being played (Latin-1), "" when there is none. */
const char *bc_hippo_name(void);
/* At the end: FALSE when a message is still with HippoPlayer. Its memory is
 * then left to it, and rexxsyslib.library must stay open. */
BOOL bc_hippo_exit(void);

#endif

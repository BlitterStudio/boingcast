/* bc_error.c - short English texts for the error codes (logs only).
 * The plain-text scroller for the log; the GUI rolls its own from the
 * catalogs. Order must match bc_error.h, one line per code. */
#include "bc_error.h"

static const char *const texts[BC_ERR_COUNT] = {
    "ok",
    "out of memory",
    "no TCP/IP stack (bsdsocket.library)",
    "cannot connect to the receiver",
    "the receiver closed the connection",
    "no answer in time",
    "unexpected answer from the receiver",
    "the receiver refused pairing",
    "wrong code",
    "this receiver uses an old pairing method that is not supported",
    "encryption check failed",
    "the network is too slow for the stream",
    "this computer is too slow for this receiver",
    "cannot read or write the stored settings",
    "cancelled",
    "the receiver turned down the session"
};

/* Code in, text out; anything off the end of the table is "unknown". */
const char *bc_error_text(bc_error e)
{
    if ((unsigned)e >= (unsigned)BC_ERR_COUNT)
        return "unknown error";
    return texts[e];
}

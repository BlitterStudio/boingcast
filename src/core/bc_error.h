/* bc_error.h - error codes shared by the core, the engine and the GUI.
 * The GUI and the catalogs map each code to a text; the core never aborts.
 * No gurus meditating here: every failure comes home as one of these.
 */
#ifndef BC_ERROR_H
#define BC_ERROR_H

typedef enum bc_error {
    BC_OK = 0,
    BC_ERR_NOMEM,           /* allocation at setup time failed */
    BC_ERR_NO_SOCKETS,      /* no bsdsocket.library */
    BC_ERR_CONNECT,         /* TCP connect to the receiver failed */
    BC_ERR_CLOSED,          /* receiver closed the connection */
    BC_ERR_TIMEOUT,         /* no answer in time */
    BC_ERR_PROTOCOL,        /* unexpected or malformed answer */
    BC_ERR_AUTH_REFUSED,    /* receiver refused pairing */
    BC_ERR_PIN_WRONG,       /* PIN did not verify */
    BC_ERR_AUTH_UNSUPPORTED,/* legacy pairing, not supported */
    BC_ERR_CRYPTO,          /* a tag did not verify, or a key was rejected */
    BC_ERR_NET_TOO_SLOW,    /* the network cannot carry the stream */
    BC_ERR_CPU_TOO_SLOW,    /* pairing or streaming over the CPU budget */
    BC_ERR_STORE,           /* credentials could not be read or written */
    BC_ERR_CANCELLED,       /* stopped by the user */
    BC_ERR_SESSION_REFUSED, /* paired, then the session was turned down (a Mac: no Accept) */
    BC_ERR_COUNT
} bc_error;

/* Short English text for logs; the GUI uses the catalog instead. */
const char *bc_error_text(bc_error e);

#endif

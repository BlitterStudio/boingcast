/* bc_cli.h - "BoingCast <receiver> <file.wav>": the portable part of the
 * command-line player, Shell-window warrior edition. The platform's main()
 * fills the options, this half does the rest. */
#ifndef BC_CLI_H
#define BC_CLI_H

#include "../host/bc_host.h"

typedef struct bc_cli_opts {
    const char *receiver;       /* address or host name */
    const char *file;           /* WAV, 16-bit, 44.1 kHz */
    unsigned port;              /* 7000 */
    bc_auth auth;               /* transient by default (falls back to PIN) */
    bc_bool airplay1;           /* plain AirPlay 1 transport */
    int volume;                 /* 0..100, -1 = leave */
    const char *password;       /* AirPlay 1 digest */
    const char *pin;            /* skip the prompt */
    bc_bool auth_given;         /* auth chosen by the user, not from mDNS */
    bc_bool list;               /* only list the receivers */
    const char *mdns_server;    /* "addr[:port]": query this host directly */
} bc_cli_opts;

/* Returns 0, 5 (warn: stopped by the user) or 10/20 (error), the good old
 * AmigaOS return codes that every script's IF WARN understands. */
int bc_cli_run(bc_host *h, const bc_cli_opts *o);

#endif

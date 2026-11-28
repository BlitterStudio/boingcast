/* main_posix.c - boingcast-pc: the CLI player on Linux/macOS, the test rig
 * that lets the protocol code get its reps in on a PC before it goes on
 * tour on the real hardware. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bc_cli.h"

static void usage(void)
{
    fprintf(stderr,
        "usage: boingcast-pc [options] <receiver> <file.wav>\n"
        "  --port N        receiver port (7000)\n"
        "  --auth MODE     transient (default, falls back to pin), pin, none, password, cast\n"
        "  --airplay1      plain AirPlay 1 transport\n"
        "  --password PW   AirPlay 1 password\n"
        "  --pin CODE      code shown by the receiver (no prompt)\n"
        "  --volume N      0..100\n"
        "  --list          list the receivers on the network\n"
        "  --mdns ADDR[:PORT]  ask this host instead of multicast\n"
        "  <receiver> is an address or a receiver name\n");
}

/* GNU-ish long options to bc_cli_opts; two positionals (receiver, file)
 * unless --list. Returns the AmigaOS-style codes of bc_cli_run(). */
int main(int argc, char **argv)
{
    bc_cli_opts o;
    bc_host *h;
    char err[128];
    int i, rc, pos = 0;

    memset(&o, 0, sizeof o);
    o.auth = BC_AUTH_TRANSIENT;
    o.volume = -1;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--port") && i + 1 < argc) o.port = (unsigned)atoi(argv[++i]);
        else if (!strcmp(a, "--auth") && i + 1 < argc) {
            const char *m = argv[++i];
            o.auth = !strcmp(m, "pin") ? BC_AUTH_PIN : !strcmp(m, "none") ? BC_AUTH_NONE :
                     !strcmp(m, "password") ? BC_AUTH_PASSWORD : !strcmp(m, "cast") ? BC_AUTH_CAST : BC_AUTH_TRANSIENT;
            o.auth_given = BC_TRUE;
        } else if (!strcmp(a, "--airplay1")) { o.airplay1 = BC_TRUE; o.auth_given = BC_TRUE; }
        else if (!strcmp(a, "--list")) o.list = BC_TRUE;
        else if (!strcmp(a, "--mdns") && i + 1 < argc) o.mdns_server = argv[++i];
        else if (!strcmp(a, "--password") && i + 1 < argc) o.password = argv[++i];
        else if (!strcmp(a, "--pin") && i + 1 < argc) o.pin = argv[++i];
        else if (!strcmp(a, "--volume") && i + 1 < argc) o.volume = atoi(argv[++i]);
        else if (a[0] == '-') { usage(); return 20; }
        else if (pos == 0) { o.receiver = a; pos++; }
        else if (pos == 1) { o.file = a; pos++; }
    }
    if (pos != 2 && !o.list) { usage(); return 20; }
    if (o.airplay1 && o.auth == BC_AUTH_TRANSIENT) o.auth = o.password ? BC_AUTH_PASSWORD : BC_AUTH_NONE;
    h = bc_host_open(err, sizeof err);
    if (!h) { fprintf(stderr, "%s\n", err); return 20; }
    rc = bc_cli_run(h, &o);
    bc_host_close(h);
    return rc;
}

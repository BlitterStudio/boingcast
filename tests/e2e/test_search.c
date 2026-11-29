/* test_search.c - the receiver search in steps, against fake_mdns.py on the
 * loopback (run_e2e.sh): it must find the same receiver as the blocking
 * form, never hold the main loop up, and leave no socket behind, however it
 * ends.  test_search 127.0.0.1:port */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "../bc_test.h"
#include "../../src/engine/bc_engine.h"

static long ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

/* the lowest free descriptor: the same before and after means no leak */
static int next_fd(void)
{
    int fd = dup(0);
    close(fd);
    return fd;
}

int main(int argc, char **argv)
{
    static bc_mdns_receiver a[16], b[16];
    char err[128], how[48];
    const char *server = argc > 1 ? argv[1] : "127.0.0.1:15353";
    bc_host *h = bc_host_open(err, sizeof err);
    bc_search *s, *s2;
    long t0, t, worst = 0, first = 0, hosted = 0;
    int fd0, n, i, turns = 0;

    if (!h) { printf("%s\n", err); return 20; }
    fd0 = next_fd();

    /* the main loop's way: poll wakes up for answers, a step never waits */
    t0 = ms();
    s = bc_search_start(h, server);
    BC_CHECK(s != NULL);
    if (!s) return 20;
    BC_CHECK(next_fd() != fd0);
    for (;;) {
        int more;
        bc_host_poll(h, 100000);
        t = ms();
        more = bc_search_step(s, 0);
        t = ms() - t;
        if (t > worst) worst = t;
        turns++;
        if (!first && bc_search_result(s, a, 16, NULL, 0) > 0) first = ms() - t0;
        if (!more) break;
    }
    t = ms() - t0;
    BC_CHECK(worst < 50);               /* ms: a step does not block */
    BC_CHECK(turns >= 15);              /* the loop kept turning (2 s in 100 ms slices) */
    BC_CHECK(first > 0 && first < 1000);
    BC_CHECK(t >= 1900 && t < 3000);
    BC_CHECK(next_fd() == fd0);         /* the window closed, and the socket with it */
    BC_CHECK(bc_search_step(s, 0) == 0);
    n = bc_search_result(s, a, 16, how, sizeof how);
    BC_CHECK(n == 1 && !strcmp(a[0].name, "TestBox") && a[0].airplay2);
    BC_CHECK(!strcmp(how, "direct query"));
    bc_search_end(s);

    /* the blocking form agrees */
    t0 = ms();
    i = bc_browse(h, server, b, 16, how, sizeof how);
    t = ms() - t0;
    BC_CHECK(i == n && !memcmp(a, b, sizeof a[0]));
    BC_CHECK(t >= 1900 && t < 3000);
    BC_CHECK(next_fd() == fd0);

    /* given up half way (connect, quit): the socket goes at once */
    s = bc_search_start(h, server);
    BC_CHECK(s && bc_search_step(s, 0) == 1);
    bc_search_end(s);
    BC_CHECK(next_fd() == fd0);
    t0 = ms();
    bc_host_poll(h, 100000);            /* and poll no longer looks at it */
    hosted = ms() - t0;
    BC_CHECK(hosted >= 90);

    /* two at once, ended in either order */
    s = bc_search_start(h, server);
    s2 = bc_search_start(h, server);
    BC_CHECK(s && s2);
    bc_search_end(s);
    bc_host_poll(h, 10000);
    BC_CHECK(bc_search_step(s2, 100) == 1);
    BC_CHECK(bc_search_step(s2, 100) == 1);
    BC_CHECK(bc_search_result(s2, b, 16, NULL, 0) == 1);
    bc_search_end(s2);
    bc_search_end(NULL);
    BC_CHECK(next_fd() == fd0);

    /* the host closes under a search: its socket goes too */
    s = bc_search_start(h, server);
    BC_CHECK(s && next_fd() != fd0);
    bc_host_close(h);
    BC_CHECK(next_fd() == fd0);
    free(s);
    return bc_test_done();
}

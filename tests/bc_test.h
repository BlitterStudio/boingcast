/* bc_test.h - the tiniest test framework this side of the Kickstart: two
 * macros, two counters, TAP output. No mallocs, no setjmp, no magic.
 * Runs unchanged on AmigaOS 3.0 (vbcc, vc.lib) and POSIX.
 */
#ifndef BC_TEST_H
#define BC_TEST_H

#include <stdio.h>
#include <string.h>

#ifdef BC_AMIGA
/* vbcc's startup code takes a stack of this size: the curve and SRP tests
 * do not fit the default 4 KB */
size_t __stack = 65536;
#endif

static int bc_t_run, bc_t_failed;

#define BC_CHECK(cond) do { \
    bc_t_run++; \
    if (cond) printf("ok %d - %s\n", bc_t_run, #cond); \
    else { bc_t_failed++; \
        printf("not ok %d - %s (%s:%d)\n", bc_t_run, #cond, __FILE__, __LINE__); } \
} while (0)

#define BC_CHECK_MEM(a, b, n) BC_CHECK(memcmp((a), (b), (n)) == 0)

/* prints the TAP plan line plus a fail tally; the result is the exit code */
static int bc_test_done(void)
{
    printf("1..%d\n", bc_t_run);
    if (bc_t_failed)
        printf("# %d of %d failed\n", bc_t_failed, bc_t_run);
    return bc_t_failed ? 10 : 0;   /* RETURN_ERROR on the Amiga */
}

#endif

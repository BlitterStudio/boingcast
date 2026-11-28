/* main_bench.c - BoingCastBench on AmigaOS or POSIX. The starting pistol:
 * QUICK (or quick, --quick) for the short run, and on AmigaOS a 64 KB stack
 * of its own when one can be had. */
#include <stdio.h>
#include <string.h>
#include "../src/host/bc_host.h"

int bc_bench_run(bc_host *h, int quick);

#ifdef BC_AMIGA
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/tasks.h>
#include <proto/exec.h>
#include "../src/bc_version.h"
static const char version[] = BC_VSTRING("BoingCastBench");
#endif

static int quick;
static int rc;

static void run(void)
{
    char err[128];
    bc_host *h = bc_host_open(err, sizeof err);
    if (!h) { printf("BoingCastBench: %s\n", err); rc = 20; return; }
    rc = bc_bench_run(h, quick);
    bc_host_close(h);
}

int main(int argc, char **argv)
{
    quick = argc > 1 && (!strcmp(argv[1], "QUICK") || !strcmp(argv[1], "quick") || !strcmp(argv[1], "--quick"));
#ifdef BC_AMIGA
    {
        /* static: after StackSwap the automatic variables of this frame
         * sit on the old stack and must not be reached through the new one */
        static struct StackSwapStruct sss;
        static APTR stack;
        stack = AllocVec(65536, MEMF_ANY);
        (void)version;
        if (stack) {
            sss.stk_Lower = stack;
            sss.stk_Upper = (ULONG)stack + 65536;
            sss.stk_Pointer = (APTR)sss.stk_Upper;
            StackSwap(&sss);
            run();
            StackSwap(&sss);
            FreeVec(stack);
            return rc;
        }
    }
#endif
    run();
    return rc;
}

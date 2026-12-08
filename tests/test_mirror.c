/* test_mirror.c - mirror mode's timing (bc_mirror_core) on the test bench:
 * the start delay, the fine tuning heard at once, drift correction and
 * starting over. The frames are numbered, so every delay can be counted
 * exactly, frame by frame, like counting rasterlines. */
#include "bc_test.h"
#include "../src/audio/bc_mirror_core.h"

#define CAP (1UL << 18)
static uint32_t store[CAP];
static uint32_t out[4096];
static uint32_t next_in;              /* the number of the next frame fed */

/* push n numbered frames into the ring, in chunks of up to 512 */
static void feed(bc_mirror_core *c, uint32_t n)
{
    uint32_t buf[512];
    while (n) {
        uint32_t k = n < 512 ? n : 512, i;
        for (i = 0; i < k; i++) buf[i] = ++next_in;   /* never 0: 0 is silence */
        bc_ring_write(&c->ring, buf, k);
        n -= k;
    }
}

/* the frames fed and taken in step, block by block, until the output plays */
static uint32_t run_until_sound(bc_mirror_core *c, uint32_t block)
{
    uint32_t fed_at_start;
    int guard = 0;
    do {
        feed(c, block);
        bc_mirror_core_take(c, out, block);
    } while (out[block - 1] == 0 && ++guard < 1000);
    fed_at_start = next_in;
    return fed_at_start;
}

/* the targets at start: the sender's 66150 frames and the cushion at 44.1 kHz, less the output's buffer */
static void test_delays(void)
{
    bc_mirror_core c;
    uint32_t i, first;
    /* in step, no fine tuning: the ring waits for 1.5 s less the output's own buffer */
    next_in = 0;
    bc_mirror_core_init(&c, store, CAP, BC_TRUE, 0, 3307, 2205);
    BC_CHECK(c.target == (unsigned long)BC_MC_SYNC_DELAY - 3307);
    run_until_sound(&c, 1024);
    /* the first sound taken is frame 1 (nothing skipped), continuous after */
    for (i = 0; i < 1024 && out[i] == 0; i++) ;
    first = out[i];
    BC_CHECK(first == 1);
    for (; i + 1 < 1024; i++) if (out[i + 1] != out[i] + 1) break;
    BC_CHECK(i + 1 == 1024);
    /* the delay in the ring now: fed - played = the target */
    BC_CHECK(bc_ring_fill(&c.ring) >= c.target - 1024 && bc_ring_fill(&c.ring) <= c.target + 1024);

    /* at once: only the smallest target */
    next_in = 0;
    bc_mirror_core_init(&c, store, CAP, BC_FALSE, 0, 1536, 512);
    BC_CHECK(c.target == 512);
    /* at once with +200 ms: 8820 frames less the output's buffer */
    bc_mirror_core_init(&c, store, CAP, BC_FALSE, 200, 1536, 512);
    BC_CHECK(c.target == 8820UL - 1536);
    /* in step with -500 ms */
    bc_mirror_core_init(&c, store, CAP, BC_TRUE, -500, 3307, 2205);
    BC_CHECK(c.target == (unsigned long)BC_MC_SYNC_DELAY - 22050 - 3307);
}

/* offset changes while playing: +100 ms inserts silence, back to 0 skips */
static void test_fine_tuning(void)
{
    bc_mirror_core c;
    uint32_t i, zeros, before, after;
    next_in = 0;
    bc_mirror_core_init(&c, store, CAP, BC_TRUE, 0, 3307, 2205);
    run_until_sound(&c, 2048);
    feed(&c, 2048); bc_mirror_core_take(&c, out, 2048);
    before = out[2047];
    /* +100 ms: exactly 4410 frames of silence, then on where it was */
    bc_mirror_core_set_offset(&c, 100);
    zeros = 0;
    for (i = 0; i < 3; i++) {
        uint32_t k;
        feed(&c, 2048);
        bc_mirror_core_take(&c, out, 2048);
        for (k = 0; k < 2048; k++) {
            if (out[k] == 0) zeros++;
            else { after = out[k]; if (zeros == 4410) break; }
        }
        if (zeros >= 4410) break;
    }
    BC_CHECK(zeros == 4410);
    BC_CHECK(c.target == (unsigned long)BC_MC_SYNC_DELAY + 4410 - 3307);
    /* -100 ms: 4410 frames skipped */
    feed(&c, 2048); bc_mirror_core_take(&c, out, 2048);
    before = out[2047];
    bc_mirror_core_set_offset(&c, 0);
    feed(&c, 2048); bc_mirror_core_take(&c, out, 2048);
    after = out[0];
    BC_CHECK(after == before + 1 + 4410);
    BC_CHECK(c.target == (unsigned long)BC_MC_SYNC_DELAY - 3307);
}

/* 1000 ppm clock drift both ways: the fill must stay in its window */
static void test_drift(void)
{
    bc_mirror_core c;
    int b;
    uint32_t lo = 0xFFFFFFFFUL, hi = 0;
    next_in = 0;
    bc_mirror_core_init(&c, store, CAP, BC_TRUE, 0, 3307, 2205);
    run_until_sound(&c, 1000);
    /* the sender's clock 1000 ppm fast: one frame more every 1000 */
    for (b = 0; b < 8000; b++) {
        uint32_t f;
        feed(&c, 1001);
        bc_mirror_core_take(&c, out, 1000);
        f = bc_ring_fill(&c.ring);
        if (b > 100) { if (f < lo) lo = f; if (f > hi) hi = f; }
    }
    BC_CHECK(c.dropped > 0);
    BC_CHECK(hi <= c.target + BC_MC_WINDOW + 1000 + 2 && lo + 1000 + BC_MC_WINDOW >= c.target);
    /* and 1000 ppm slow: frames repeated, fill held */
    lo = 0xFFFFFFFFUL; hi = 0;
    for (b = 0; b < 8000; b++) {
        uint32_t f;
        feed(&c, 999);
        bc_mirror_core_take(&c, out, 1000);
        f = bc_ring_fill(&c.ring);
        if (b > 6000) { if (f < lo) lo = f; if (f > hi) hi = f; }
    }
    BC_CHECK(c.repeated > 0);
    BC_CHECK(lo + BC_MC_WINDOW + 1000 >= c.target);
    BC_CHECK(c.underruns == 0);
}

/* the feed stops and comes back: underrun, silence, then a clean restart */
static void test_start_over(void)
{
    bc_mirror_core c;
    uint32_t i;
    int silent = 1;
    next_in = 0;
    bc_mirror_core_init(&c, store, CAP, BC_FALSE, 0, 1536, 512);
    run_until_sound(&c, 512);
    /* the program stops feeding: the ring runs dry, the output goes silent */
    for (i = 0; i < 10; i++) bc_mirror_core_take(&c, out, 512);
    BC_CHECK(c.underruns > 0 && !c.started);
    /* it feeds again: silence until the delay is there once more */
    feed(&c, 256);
    bc_mirror_core_take(&c, out, 256);
    for (i = 0; i < 256; i++) if (out[i]) silent = 0;
    BC_CHECK(silent);
    feed(&c, 512);
    bc_mirror_core_take(&c, out, 512);
    BC_CHECK(c.started && out[0] != 0);
}

/* an output that stood still (its card taken) and starts anew: only the
 * newest sound is kept, exactly the target's worth */
static void test_resync(void)
{
    bc_mirror_core c;
    uint32_t t;
    next_in = 0;
    bc_mirror_core_init(&c, store, CAP, BC_TRUE, 0, 9261, 1764);
    t = c.target;
    /* too little in the ring: nothing plays yet */
    feed(&c, t / 2);
    bc_mirror_core_resync(&c);
    BC_CHECK(!c.started && bc_ring_fill(&c.ring) == t / 2);
    bc_mirror_core_take(&c, out, 882);
    BC_CHECK(out[0] == 0 && out[881] == 0);
    /* far too much (the output waited for seconds): cut down to the target,
     * and the next frame out is the one the target's worth back */
    feed(&c, 3 * t);
    bc_mirror_core_resync(&c);
    BC_CHECK(c.started && bc_ring_fill(&c.ring) == t);
    bc_mirror_core_take(&c, out, 882);
    BC_CHECK(out[0] == next_in - t + 1 && out[881] == next_in - t + 882);
    BC_CHECK(c.dropped == 0 && c.repeated == 0 && c.underruns == 0);
    /* a jump still owed from a change of the fine tuning is void after it */
    bc_mirror_core_set_offset(&c, 100);
    BC_CHECK(c.jump != 0);
    feed(&c, 2 * c.target);
    bc_mirror_core_resync(&c);
    BC_CHECK(c.jump == 0 && bc_ring_fill(&c.ring) == c.target);
}

int main(void)
{
    test_resync();
    test_delays();
    test_fine_tuning();
    test_drift();
    test_start_over();
    return bc_test_done();
}

/* bc_glyph.c - the speaker glyph of the title-bar button, drawn from its
 * geometry at any height instead of scaling a bitmap: a box and a cone,
 * waves as ring segments row by row, an error cross. Only integer maths;
 * the caller fills the spans (Amiga: RectFill, PC tests: a pixel buffer). */
#include "bc_glyph.h"

static int isqrt(long v)
{
    long r = 0, b = 1L << 30;
    if (v <= 0) return 0;
    while (b > v) b >>= 2;
    while (b) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; }
        else r >>= 1;
        b >>= 2;
    }
    return (int)r;
}

/* Shared geometry for a height. */
typedef struct geo { int m, ih, t, bw, bh, cw, sp, r0; } geo;

static void geometry(int h, geo *g)
{
    g->m = h >= 12 ? h / 8 : 1;        /* margin top and bottom */
    g->ih = h - 2 * g->m;              /* glyph height */
    if (g->ih < 5) g->ih = 5;
    g->t = g->ih >= 14 ? 2 : 1;        /* line thickness */
    g->bw = (g->ih * 22 + 50) / 100;
    g->bh = (g->ih * 40 + 50) / 100;
    g->cw = (g->ih * 26 + 50) / 100;
    if (g->bw < 2) g->bw = 2;
    if (g->bh < 2) g->bh = 2;
    if (g->cw < 2) g->cw = 2;
    g->sp = g->ih * 20 / 100;          /* wave spacing, at least a free pixel */
    if (g->sp < g->t + 2) g->sp = g->t + 2;
    g->r0 = g->ih / 6 + g->ih * 12 / 100;
}

int bc_glyph_width(int h)
{
    geo g;
    geometry(h, &g);
    return g.bw + g.cw + g.r0 + 3 * g.sp - g.ih / 6 + 2;
}

void bc_glyph_speaker(int x0, int y0, int h, int waves,
                      bc_glyph_fill fill, void *ctx)
{
    geo g;
    int ih, cy2, t, bw, bh, cw, x, y, k, mouth;
    geometry(h, &g);
    ih = g.ih; t = g.t; bw = g.bw; bh = g.bh; cw = g.cw;
    cy2 = 2 * y0 + 2 * g.m + ih - 1;   /* twice the centre row */
    /* box: centred, bh rows */
    y = (cy2 + 1 - bh) / 2;
    fill(ctx, x0, y, x0 + bw - 1, y + bh - 1, BC_INK_BODY);
    /* cone: from the box height to the full height, column by column */
    for (x = 0; x < cw; x++) {
        int half2 = bh + (ih - bh) * (x + 1) / cw;      /* twice the half height */
        int top = (cy2 + 1 - half2) / 2;
        fill(ctx, x0 + bw + x, top, x0 + bw + x, top + half2 - 1, BC_INK_BODY);
    }
    mouth = x0 + bw + cw;              /* waves start here */
    if (waves < 0) {                   /* error: a cross where the waves are */
        int s = ih * 45 / 100, cx = mouth + 1 + ih * 30 / 100, cyr = cy2 / 2;
        for (k = -s / 2; k <= s / 2; k++) {
            fill(ctx, cx + k, cyr + k, cx + k + t - 1, cyr + k, BC_INK_CROSS);
            fill(ctx, cx + k, cyr - k, cx + k + t - 1, cyr - k, BC_INK_CROSS);
        }
        return;
    }
    /* waves: ring segments around (mouth - ih/6, centre), +-50 degrees */
    for (k = 1; k <= 3; k++) {
        int r = g.r0 + k * g.sp;
        int ink = k <= waves ? BC_INK_WAVE : BC_INK_DIM;
        int cx = mouth - ih / 6;
        int ry;
        for (ry = -r; ry <= r; ry++) {
            long dy2 = (long)ry * 2 + (cy2 & 1);              /* twice the row offset */
            long out2 = (long)r * r * 4 - dy2 * dy2;
            long in2 = (long)(r - t) * (r - t) * 4 - dy2 * dy2;
            int xo, xi;
            if (out2 < 0) continue;
            if ((cy2 + dy2) / 2 < y0 || (cy2 + dy2) / 2 >= y0 + h) continue;   /* stay in the bar */
            xo = isqrt(out2) / 2;
            xi = in2 > 0 ? isqrt(in2) / 2 : 0;
            if (100 * (dy2 < 0 ? -dy2 : dy2) > 238L * xo) continue;   /* outside +-50 deg */
            if (xi < xo - t) xi = xo - t;
            fill(ctx, cx + xi + 1, (int)((cy2 + dy2) / 2), cx + xo, (int)((cy2 + dy2) / 2), ink);
        }
    }
}

/* bc_glyph.c - the BoingCast ball at any height, for the title-bar button
 * and the requesters: a checkered ball with a one-pixel outline, and up to
 * its upper right three rings (lit by state) or an error cross.
 *
 * No bitmaps, no scaling blur: the ball is computed from its geometry, row
 * by row, in 1/16 pixel fixed point with integer maths only, so it comes
 * out crisp at every bar height and no FPU is harmed. Adjacent pixels of
 * one ink are merged into runs and handed to the caller (Amiga: RectFill,
 * PC tests: a pixel buffer), which keeps the blitter calls few. */
#include "bc_glyph.h"

/* integer square root, the classic bit-pair method: one subtract and two
 * shifts per step, no multiply, no FPU */
static long isqrt(long v)
{
    long r = 0, b = 1L << 30;
    if (v <= 0) return 0;
    while (b > v) b >>= 2;
    while (b) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; }
        else r >>= 1;
        b >>= 2;
    }
    return r;
}

/* division that rounds towards minus infinity (C rounds towards zero), so
 * the checker squares keep their size on both sides of the centre */
static long floordiv(long a, long b)
{
    long q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) q--;
    return q;
}

/* margin, inner height, aspect; radius, ring thickness, ring radii, centre */
typedef struct geo { int m, hh, ax; long r, t, rr[3], cx, cy; } geo;

/* The blueprint, all in 1/16 px. r: ball radius; rings at 1.5, 2 and 2.5 r,
 * from 8 to 55 degrees up; m: the margin above and below (h/12). */
static void geometry(int x0, int y0, int h, int ax, geo *g)
{
    g->ax = ax < 4 ? 4 : ax > 32 ? 32 : ax;
    g->m = h >= 12 ? h / 12 : 0;
    g->hh = h - 2 * g->m;
    g->r = (long)g->hh * 16 * 100 / 320;
    if (g->r < 40) g->r = 40;                           /* 2.5 px at least */
    g->t = g->r / 5 < 16 ? 16 : g->r / 5;               /* ring thickness */
    g->rr[0] = g->r * 150 / 100;
    g->rr[1] = g->r * 200 / 100;
    g->rr[2] = g->r * 250 / 100;
    g->cx = (long)x0 * 16 + (g->r + 8) * g->ax / 8;
    g->cy = (long)(y0 + g->m + g->hh) * 16 - g->r - 8;
}

int bc_glyph_width(int h, int ax)
{
    geo g;
    geometry(0, 0, h, ax, &g);
    /* the outer ring reaches furthest right at 8 degrees: cos 8 = 0.99 */
    return (int)((g.cx + (g.rr[2] * 99 / 100 + g.t / 2) * g.ax / 8 + 15) / 16) + 1;
}

/* a pixel column's distance from the centre, in square units (the aspect
 * squeezed out, so a circle is a circle) */
#define DX(x) ((((long)(x) * 16 + 8 - g.cx) * 8) / g.ax)

typedef struct span { bc_glyph_fill fill; void *ctx; int x0, y0, x1, y1; } span;

/* one pixel run, clipped to the glyph's box */
static void run(span *s, int xa, int xb, int y, int ink)
{
    if (y < s->y0 || y > s->y1) return;
    if (xa < s->x0) xa = s->x0;
    if (xb > s->x1) xb = s->x1;
    if (xa <= xb) s->fill(s->ctx, xa, y, xb, y, ink);
}

/* This is where the ball gets rolled: per rasterline first the ball as
 * runs of one ink, then each ring's pixels inside its band and angle, and
 * for an error a cross where the rings would be. */
void bc_glyph_ball(int x0, int y0, int h, int ax, int waves, bc_glyph_fill fill, void *ctx)
{
    geo g;
    span s;
    int x, y, xr = 0, w;
    long r2, ri2;
    geometry(x0, y0, h, ax, &g);
    w = bc_glyph_width(h, ax);
    s.fill = fill; s.ctx = ctx; s.x0 = x0; s.y0 = y0; s.x1 = x0 + w - 1; s.y1 = y0 + h - 1;
    r2 = g.r * g.r;
    ri2 = (g.r - 16) * (g.r - 16);
    for (y = y0; y < y0 + h; y++) {
        long dy = (long)y * 16 + 8 - g.cy;
        int start = -1, cur = -1;
        /* the ball: runs of one ink along the row, flushed on each colour change */
        for (x = x0; x < x0 + w; x++) {
            long dx = DX(x), d2 = dx * dx + dy * dy;
            int ink = -1;
            if (d2 < r2) {
                if (d2 > ri2) ink = BC_INK_BODY;
                else {
                    long half = isqrt(r2 - dy * dy);                     /* half width of this row */
                    long c = floordiv(20 * dx + 3 * half, 10 * (half ? half : 1));   /* 4 columns, turned a bit */
                    long b = floordiv(8 * dy + g.r, 4 * g.r);                    /* 4 bands, tilted */
                    ink = ((c + b) & 1) ? BC_INK_BALL_A : BC_INK_BALL_B;
                }
            }
            if (ink != cur) {
                if (cur >= 0) run(&s, start, x - 1, y, cur);
                cur = ink;
                start = x;
            }
        }
        if (cur >= 0) run(&s, start, x0 + w - 1, y, cur);
        if (waves < 0) continue;
        /* the rings: per ring, the pixels of this row inside its band and angle
         * (only above the centre; one column past the box closes an open run) */
        {
            int k;
            for (k = 0; k < 3; k++) {
                int ink = k < waves ? BC_INK_WAVE : BC_INK_DIM, a = -1;
                long lo = g.rr[k] - g.t / 2, hi = g.rr[k] + g.t / 2;
                if (dy >= 0) break;
                for (x = x0; x <= x0 + w; x++) {
                    long dx = DX(x), d = isqrt(dx * dx + dy * dy);
                    int in = x < x0 + w && dx > 0 && d >= lo && d <= hi &&
                             -dy * 100 >= 14 * dx && -dy * 100 <= 143 * dx;
                    if (in && a < 0) a = x;
                    if (!in && a >= 0) { run(&s, a, x - 1, y, ink); a = -1; xr = x; }
                }
            }
        }
    }
    (void)xr;
    if (waves < 0) {                    /* error: a cross where the rings would sing */
        long cx = g.cx + g.rr[1] * 82 / 100 * g.ax / 8, cy = g.cy - g.rr[1] * 57 / 100;   /* at 35 degrees */
        int half = (int)(g.r * 7 / 10 / 16), k, tp = (int)(g.t * g.ax / 8 / 16);
        int px = (int)(cx / 16), py = (int)(cy / 16);
        if (tp < 1) tp = 1;
        for (k = -half; k <= half; k++) {
            int kx = k * g.ax / 8;
            run(&s, px + kx, px + kx + tp + g.ax / 8 - 1, py + k, BC_INK_CROSS);
            run(&s, px + kx, px + kx + tp + g.ax / 8 - 1, py - k, BC_INK_CROSS);
        }
    }
}

/* The badge, drawn once in a pixel editor of the old school: o outline,
 * a/b the checks (d/e mark their shaded edge, drawn in the same inks for
 * now), 1-3 the waves, . the bar. */
static const char *const badge[BC_BADGE_H] = {
    "....oooo.............",
    "..oobbaaoo.........3.",
    ".obbbaaabbo....2....3",
    ".obbbaaabbo.1...2...3",
    "oaaabbbaaado.1..2...3",
    "oaaabbbaaado.1..2...3",
    "oaaabbbaaado.1..2...3",
    "obbbaaabbbeo.1..2...3",
    ".obbaaabbeo.1...2...3",
    ".obbaaabbeo....2....3",
    "..ooaabdoo.........3.",
    "....oooo.............",
};

/* the error cross where the waves would be: 5 x 5, centred on wave 2 */
static int badge_cross(int x, int y)
{
    int dx = x - 16, dy = y - 6;
    return dx >= -2 && dx <= 2 && (dy == dx || dy == -dx);
}

void bc_glyph_badge(int x0, int y0, int waves, bc_glyph_fill fill, void *ctx)
{
    int x, y;
    for (y = 0; y < BC_BADGE_H; y++) {
        int start = 0, cur = -1;
        for (x = 0; x <= BC_BADGE_W; x++) {
            int ink = -1;
            char c = x < BC_BADGE_W ? badge[y][x] : '.';
            switch (c) {
            case 'o': ink = BC_INK_BODY; break;
            case 'a': case 'd': ink = BC_INK_BALL_A; break;
            case 'b': case 'e': ink = BC_INK_BALL_B; break;
            case '1': case '2': case '3':
                ink = waves < 0 ? -1 : c - '0' <= waves ? BC_INK_WAVE : BC_INK_DIM;
                break;
            default: break;
            }
            if (waves < 0 && x < BC_BADGE_W && x > 11 && badge_cross(x, y)) ink = BC_INK_CROSS;
            if (ink != cur) {               /* flush the run of the previous ink */
                if (cur >= 0) fill(ctx, x0 + start, y0 + y, x0 + x - 1, y0 + y, cur);
                cur = ink;
                start = x;
            }
        }
    }
}

/* bc_glyph.h - the BoingCast ball (the program icon's motif), rendered at
 * any height for the title-bar button and the requesters. A tip of the hat
 * to the one and only Boing Ball, now with sound waves (see bc_glyph.c). */
#ifndef BC_GLYPH_H
#define BC_GLYPH_H

/* the palette slots: outline, the ball's two checker colours, lit rings,
 * dim rings, error cross */
enum { BC_INK_BODY, BC_INK_BALL_A, BC_INK_BALL_B, BC_INK_WAVE, BC_INK_DIM, BC_INK_CROSS, BC_INK_COUNT };

/* The caller's brush: fill the span x0..x1, y0..y1 (inclusive) with an ink. */
typedef void (*bc_glyph_fill)(void *ctx, int x0, int y0, int x1, int y1, int ink);

/* Width of the glyph for a height. ax is the pixel aspect in eighths: 8 for
 * square pixels, 16 where a pixel is twice as tall as wide (640x256), so
 * the ball stays round on every screen mode. No egg-shaped boings here. */
int bc_glyph_width(int h, int ax);
/* Draw at (x0, y0), h pixels high: the ball, and up to its upper right the
 * rings. waves: 0..3 lit rings (the others dim), -1 an error cross. */
void bc_glyph_ball(int x0, int y0, int h, int ax, int waves, bc_glyph_fill fill, void *ctx);

/* The title-bar badge: the ball as hand-set pixel art, 12 px high, and
 * three waves, sized like the system gadgets next to it (square pixels;
 * other screens get bc_glyph_ball). waves as for the ball. Pixel by
 * pixel, no maths: at this size an artist beats a formula. */
#define BC_BADGE_W 21
#define BC_BADGE_H 12
void bc_glyph_badge(int x0, int y0, int waves, bc_glyph_fill fill, void *ctx);

#endif

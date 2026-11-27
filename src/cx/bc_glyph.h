/* bc_glyph.h - the title-bar speaker, drawn at any height (see bc_glyph.c). */
#ifndef BC_GLYPH_H
#define BC_GLYPH_H

enum { BC_INK_BODY, BC_INK_WAVE, BC_INK_DIM, BC_INK_CROSS };

/* Fill the span x0..x1, y0..y1 (inclusive) with an ink. */
typedef void (*bc_glyph_fill)(void *ctx, int x0, int y0, int x1, int y1, int ink);

/* Width of the glyph for a height. */
int bc_glyph_width(int h);
/* Draw at (x0, y0), h pixels high. waves: 0..3 lit waves (the others are
 * drawn dim), -1 for an error cross. */
void bc_glyph_speaker(int x0, int y0, int h, int waves, bc_glyph_fill fill, void *ctx);

#endif

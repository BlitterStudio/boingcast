/* bc_tone.h - bass and treble for what goes to the receiver: two gentle
 * shelves (first order), integer maths, three 16-bit multiplies a sample.
 * Off (0/0) the sound passes untouched, bit for bit. */
#ifndef BC_TONE_H
#define BC_TONE_H

#include "../core/bc_types.h"

#define BC_TONE_BASS_MIN    0           /* dB */
#define BC_TONE_BASS_MAX    12
#define BC_TONE_TREBLE_MIN  (-12)
#define BC_TONE_TREBLE_MAX  6

typedef struct bc_tone {
    int bass, treble;                   /* dB, clamped */
    bc_bool on;
    int32_t kx, kb, kt;                 /* Q12: direct, bass band, treble band */
    int32_t lo[2], hi[2];               /* the two low-passes of each channel, Q8 */
} bc_tone;

void bc_tone_init(bc_tone *t);
/* New settings. A boost lowers the rest instead of overdriving: the loudest
 * band stays at full scale, so nothing clips that was not clipped before
 * (rounding and the treble boost of a square wave are caught by clamping). */
void bc_tone_set(bc_tone *t, int bass, int treble);
/* n frames in place, the ring's layout: left in the high word. */
void bc_tone_run(bc_tone *t, uint32_t *f, uint32_t n);
/* The response in tenths of a dB at step i of 0..32 on a log scale from
 * 31 Hz to 16 kHz, for the window's curve. */
int bc_tone_curve(int bass, int treble, int i);

#endif

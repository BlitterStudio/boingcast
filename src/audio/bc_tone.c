/* bc_tone.c - bass and treble (see bc_tone.h).
 *
 * y = kx * x + kb * low(x, 220 Hz) + kt * (x - low(x, 2 kHz)), with two
 * one-pole low-passes whose coefficients are shifts. A boost of g adds
 * (g - 1) of its band; everything is then scaled by the largest boost, so
 * the boosted band ends at full scale and the rest below it. */
#include "bc_tone.h"

/* 10^(dB/20) in Q12, 0..12 dB */
static const int32_t gain[13] = { 4096, 4596, 5157, 5786, 6492, 7284, 8173, 9170, 10289, 11544, 12953, 14533, 16306 };

void bc_tone_init(bc_tone *t)
{
    t->bass = t->treble = 0;
    bc_tone_set(t, 0, 0);
}

void bc_tone_set(bc_tone *t, int bass, int treble)
{
    int32_t gb, gt, top;
    bc_bool on;
    if (bass < BC_TONE_BASS_MIN) bass = BC_TONE_BASS_MIN;
    if (bass > BC_TONE_BASS_MAX) bass = BC_TONE_BASS_MAX;
    if (treble < BC_TONE_TREBLE_MIN) treble = BC_TONE_TREBLE_MIN;
    if (treble > BC_TONE_TREBLE_MAX) treble = BC_TONE_TREBLE_MAX;
    on = bass != 0 || treble != 0;
    if (!on || !t->on) t->lo[0] = t->lo[1] = t->hi[0] = t->hi[1] = 0;
    t->bass = bass;
    t->treble = treble;
    gb = gain[bass];
    gt = treble >= 0 ? gain[treble] : 4096L * 4096L / gain[-treble];
    top = gb > gt ? gb : gt;
    if (top < 4096) top = 4096;
    t->kx = 4096L * 4096L / top;
    t->kb = (gb - 4096) * 4096L / top;
    t->kt = (gt - 4096) * 4096L / top;
    t->on = on;
}

void bc_tone_run(bc_tone *t, uint32_t *f, uint32_t n)
{
    int32_t l0 = t->lo[0], l1 = t->lo[1], h0 = t->hi[0], h1 = t->hi[1];
    int32_t kx = t->kx, kb = t->kb, kt = t->kt;
    if (!t->on) return;
    while (n--) {
        int32_t a = (int16_t)(*f >> 16), b = (int16_t)(*f & 0xFFFF), y, z;
        l0 += (a * 256 - l0) >> 5;
        h0 += (a * 256 - h0) >> 2;
        l1 += (b * 256 - l1) >> 5;
        h1 += (b * 256 - h1) >> 2;
        y = (kx * a + kb * (l0 >> 8) + kt * (a - (h0 >> 8)) + 2048) >> 12;
        z = (kx * b + kb * (l1 >> 8) + kt * (b - (h1 >> 8)) + 2048) >> 12;
        if (y > 32767) y = 32767; else if (y < -32768) y = -32768;
        if (z > 32767) z = 32767; else if (z < -32768) z = -32768;
        *f++ = (uint32_t)(y & 0xFFFF) << 16 | (uint32_t)(z & 0xFFFF);
    }
    t->lo[0] = l0; t->lo[1] = l1; t->hi[0] = h0; t->hi[1] = h1;
}

/* how much of a band's dB is heard at each step, in 256ths */
static const uint8_t wb[33] = { 254, 253, 251, 249, 246, 241, 235, 226, 215, 200, 182, 162, 140, 117, 95, 75, 58,
                                45, 34, 26, 20, 16, 13, 11, 9, 9, 8, 7, 7, 7, 7, 7, 7 };
static const uint8_t wt[33] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 2, 3, 4, 6, 9, 12, 18, 25, 34, 47, 62, 79, 98, 117,
                                136, 152, 166, 178, 186, 192, 197, 200 };

int bc_tone_curve(int bass, int treble, int i)
{
    if (i < 0) i = 0;
    if (i > 32) i = 32;
    return (bass * 10 * wb[i] + treble * 10 * wt[i]) / 256;
}

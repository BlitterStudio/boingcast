/* bc_wav.h - minimal RIFF/WAVE reader: 16-bit PCM, mono or stereo.
 *
 * Just enough RIFF to feed a WAV file into the streamer; anything fancier
 * gets a polite error string instead of noise. */
#ifndef BC_WAV_H
#define BC_WAV_H

#include <stdio.h>
#include "../core/bc_types.h"

typedef struct bc_wav {
    FILE *f;
    uint32_t rate, frames_left, frames_total;
    int channels;
} bc_wav;

/* 0 on success; err gets a short reason otherwise. */
int bc_wav_open(bc_wav *w, const char *path, const char **err);
/* Up to max frames as packed stereo longs (L in the high 16 bits).
 * Returns the frames read, 0 at the end. */
uint32_t bc_wav_read(bc_wav *w, uint32_t *frames, uint32_t max);
void bc_wav_close(bc_wav *w);

#endif

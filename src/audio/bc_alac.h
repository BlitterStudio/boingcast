/* bc_alac.h - ALAC frames for the AirPlay realtime stream.
 *
 * The receiver insists on ALAC, so ALAC it gets, in its laziest form.
 * Uncompressed frames: stereo element, isNotCompressed = 1,
 * 352 x {L16, R16}, END tag, byte aligned.
 */
#ifndef BC_ALAC_H
#define BC_ALAC_H

#include "../core/bc_types.h"

#define BC_ALAC_FRAMES      352
#define BC_ALAC_MAX_BYTES   (3 + BC_ALAC_FRAMES * 4 + 1)

/* C reference of bc_kernels.alac_pack. */
size_t bc_alac_pack_c(uint8_t *out, const int16_t *frames);

/* The same output without a per-bit loop (the default kernel, the fast lane). */
size_t bc_alac_pack_fast(uint8_t *out, const int16_t *frames);

/* True if all frames are zero (digital silence). */
bc_bool bc_audio_is_silent(const int16_t *frames, size_t count);

#endif

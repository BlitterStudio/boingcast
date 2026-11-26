/* bc_alac.c - uncompressed ALAC frames, C reference.
 *
 * Bit layout (MSB first), as airplay2-sender-cpp writes it:
 *   3 bits element type 1 (channel pair), 4 bits 0, 12 bits 0,
 *   1 bit hasSize 0, 2 bits wasted bytes 0, 1 bit isNotCompressed 1,
 *   352 x {L16, R16}, 3 bits END (7), zero padding to a byte.
 */
#include "bc_alac.h"

typedef struct bitw {
    uint8_t *p;
    uint32_t acc;   /* pending bits, right aligned; never more than 23 */
    int n;
} bitw;

static void put(bitw *w, uint32_t value, int bits)
{
    w->acc = (w->acc << bits) | (value & ((1UL << bits) - 1));
    w->n += bits;
    while (w->n >= 8) {
        w->n -= 8;
        *w->p++ = (uint8_t)(w->acc >> w->n);
    }
}

size_t bc_alac_pack_c(uint8_t *out, const int16_t *frames)
{
    bitw w;
    int i;

    w.p = out;
    w.acc = 0;
    w.n = 0;
    put(&w, 1, 3);
    put(&w, 0, 4);
    put(&w, 0, 12);
    put(&w, 0, 1);
    put(&w, 0, 2);
    put(&w, 1, 1);
    for (i = 0; i < BC_ALAC_FRAMES * 2; i++)
        put(&w, (uint16_t)frames[i], 16);
    put(&w, 7, 3);
    if (w.n > 0)
        *w.p++ = (uint8_t)(w.acc << (8 - w.n));
    return (size_t)(w.p - out);
}

bc_bool bc_audio_is_silent(const int16_t *frames, size_t count)
{
    uint16_t any = 0;
    size_t i;

    for (i = 0; i < count * 2; i++)
        any |= (uint16_t)frames[i];
    return any == 0;
}

/* bc_alac.c - uncompressed ALAC frames, C reference plus the fast path.
 *
 * "Apple Lossless" with the lossless part switched off: raw PCM wrapped in
 * the thinnest ALAC envelope the receiver will swallow. No predictor, no
 * Rice coder, no cycles wasted on compression.
 *
 * Bit layout (MSB first), as airplay2-sender-cpp writes it:
 *   3 bits element type 1 (channel pair), 4 bits 0, 12 bits 0,
 *   1 bit hasSize 0, 2 bits wasted bytes 0, 1 bit isNotCompressed 1,
 *   352 x {L16, R16}, 3 bits END (7), zero padding to a byte.
 */
#include "bc_alac.h"

/* the humble bit writer: MSB first, flushes whole bytes as soon as it can */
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

/* The reference packer: one put() per field, slow, obvious, and the
 * yardstick the fast kernel is measured against. Header, 352 stereo frames,
 * END tag, pad to a byte. Returns the bytes written. */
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

/* Digital silence detector: OR every sample together, one compare at the
 * end. No early exit, no branch in the loop, just a straight run. */
bc_bool bc_audio_is_silent(const int16_t *frames, size_t count)
{
    uint16_t any = 0;
    size_t i;

    for (i = 0; i < count * 2; i++)
        any |= (uint16_t)frames[i];
    return any == 0;
}

/* Fast version, and this is where the magic happens: the 23-bit header
 * leaves the samples 7 bits off byte alignment, so each 16-bit sample is
 * shifted into a 32-bit accumulator that always holds 7 pending bits before
 * the next sample. Two bytes out per sample, no per-bit loop. */
size_t bc_alac_pack_fast(uint8_t *out, const int16_t *frames)
{
    uint8_t *p = out;
    uint32_t acc;
    int i;
    /* header 001 0000 000000000000 0 00 1 = 0x100001 (23 bits) */
    p[0] = 0x20;
    p[1] = 0x00;
    acc = 0x01;                   /* the last 7 header bits, right aligned */
    p += 2;
    for (i = 0; i < BC_ALAC_FRAMES * 2; i++) {
        acc = (acc << 16) | (uint16_t)frames[i];       /* 23 bits pending */
        p[0] = (uint8_t)(acc >> 15);
        p[1] = (uint8_t)(acc >> 7);
        p += 2;
        acc &= 0x7F;                                   /* 7 bits stay */
    }
    acc = (acc << 3) | 7;                              /* END tag: 10 bits, roll credits */
    p[0] = (uint8_t)(acc >> 2);
    p[1] = (uint8_t)(acc << 6);
    return (size_t)(p + 2 - out);
}

/* bc_wav.c - RIFF/WAVE reader (little-endian samples on any host).
 *
 * Intel byte order meets a big-endian Motorola: every field is assembled
 * byte by byte, so the same code runs on the 68k and on any other host.
 * Chunks are walked until "fmt " and "data" show up; everything else is
 * skipped (with RIFF's pad byte for odd lengths). */
#include <string.h>
#include "bc_wav.h"

static uint32_t le32(const uint8_t *p) { return bc_get_le32(p); }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

/* Open path, check RIFF/WAVE, walk the chunks, accept 16-bit PCM mono or
 * stereo, stop at the start of "data". 0 on success, -1 with *err set. */
int bc_wav_open(bc_wav *w, const char *path, const char **err)
{
    uint8_t h[12], ch[8], fmt[16];
    bc_bool have_fmt = BC_FALSE;
    memset(w, 0, sizeof *w);
    w->f = fopen(path, "rb");
    if (!w->f) { *err = "cannot open the file"; return -1; }
    if (fread(h, 1, 12, w->f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) {
        *err = "not a WAV file";
        goto bad;
    }
    for (;;) {
        uint32_t len;
        if (fread(ch, 1, 8, w->f) != 8) { *err = "no audio data in the file"; goto bad; }
        len = le32(ch + 4);
        /* a length that cannot be real (a broken file) would seek backwards */
        if (len > 0x7FFFFFF0UL && memcmp(ch, "data", 4)) { *err = "broken WAV file"; goto bad; }
        if (!memcmp(ch, "fmt ", 4)) {
            if (len < 16 || fread(fmt, 1, 16, w->f) != 16) { *err = "broken format chunk"; goto bad; }
            if (len > 16 && fseek(w->f, (long)(len - 16 + (len & 1)), SEEK_CUR)) { *err = "broken WAV file"; goto bad; }
            if (le16(fmt) != 1 && le16(fmt) != 0xFFFE) { *err = "only uncompressed PCM is supported"; goto bad; }
            w->channels = le16(fmt + 2);
            w->rate = le32(fmt + 4);
            if (le16(fmt + 14) != 16) { *err = "only 16-bit samples are supported"; goto bad; }
            if (w->channels != 1 && w->channels != 2) { *err = "only mono or stereo is supported"; goto bad; }
            have_fmt = BC_TRUE;
        } else if (!memcmp(ch, "data", 4)) {
            if (!have_fmt) { *err = "data before format"; goto bad; }
            w->frames_left = w->frames_total = len / (uint32_t)(2 * w->channels);
            return 0;
        } else {
            if (fseek(w->f, (long)(len + (len & 1)), SEEK_CUR)) { *err = "broken WAV file"; goto bad; }
        }
    }
bad:
    fclose(w->f);
    w->f = NULL;
    return -1;
}

/* Pull up to max frames in 256-frame gulps through a stack buffer and pack
 * each one as L << 16 | R; mono is duplicated onto both sides. */
uint32_t bc_wav_read(bc_wav *w, uint32_t *frames, uint32_t max)
{
    uint8_t buf[4 * 256];
    uint32_t done = 0;
    while (done < max && w->frames_left) {
        uint32_t want = max - done, i, got;
        size_t bpf = (size_t)(2 * w->channels);
        if (want > 256) want = 256;
        if (want > w->frames_left) want = w->frames_left;
        got = (uint32_t)(fread(buf, bpf, want, w->f));
        if (!got) { w->frames_left = 0; break; }
        for (i = 0; i < got; i++) {
            uint16_t l = le16(buf + i * bpf), r = w->channels == 2 ? le16(buf + i * bpf + 2) : l;
            frames[done + i] = ((uint32_t)l << 16) | r;
        }
        done += got;
        w->frames_left -= got;
    }
    return done;
}

void bc_wav_close(bc_wav *w)
{
    if (w->f) fclose(w->f);
    w->f = NULL;
}

/* bc_md5.c - MD5 after RFC 1321.
 *
 * The old warhorse, here only for RTSP digest auth: compact, table driven,
 * one loop for all 64 steps instead of four unrolled rounds. Small beats
 * fast for a handshake hash. */
#include <string.h>
#include "bc_md5.h"

/* the sine-derived step constants, then the per-step rotate amounts */
static const uint32_t K[64] = {
    0xd76aa478UL, 0xe8c7b756UL, 0x242070dbUL, 0xc1bdceeeUL, 0xf57c0fafUL, 0x4787c62aUL,
    0xa8304613UL, 0xfd469501UL, 0x698098d8UL, 0x8b44f7afUL, 0xffff5bb1UL, 0x895cd7beUL,
    0x6b901122UL, 0xfd987193UL, 0xa679438eUL, 0x49b40821UL, 0xf61e2562UL, 0xc040b340UL,
    0x265e5a51UL, 0xe9b6c7aaUL, 0xd62f105dUL, 0x02441453UL, 0xd8a1e681UL, 0xe7d3fbc8UL,
    0x21e1cde6UL, 0xc33707d6UL, 0xf4d50d87UL, 0x455a14edUL, 0xa9e3e905UL, 0xfcefa3f8UL,
    0x676f02d9UL, 0x8d2a4c8aUL, 0xfffa3942UL, 0x8771f681UL, 0x6d9d6122UL, 0xfde5380cUL,
    0xa4beea44UL, 0x4bdecfa9UL, 0xf6bb4b60UL, 0xbebfbc70UL, 0x289b7ec6UL, 0xeaa127faUL,
    0xd4ef3085UL, 0x04881d05UL, 0xd9d4d039UL, 0xe6db99e5UL, 0x1fa27cf8UL, 0xc4ac5665UL,
    0xf4292244UL, 0x432aff97UL, 0xab9423a7UL, 0xfc93a039UL, 0x655b59c3UL, 0x8f0ccc92UL,
    0xffeff47dUL, 0x85845dd1UL, 0x6fa87e4fUL, 0xfe2ce6e0UL, 0xa3014314UL, 0x4e0811a1UL,
    0xf7537e82UL, 0xbd3af235UL, 0x2ad7d2bbUL, 0xeb86d391UL
};
static const uint8_t R[64] = {
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
    5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
    6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21
};

/* one 64-byte block: 64 steps, the round function and message index g
 * switch every 16 steps */
static void block(uint32_t h[4], const uint8_t *p)
{
    uint32_t w[16], a = h[0], b = h[1], c = h[2], d = h[3], f, t;
    int i, g;
    for (i = 0; i < 16; i++)
        w[i] = bc_get_le32(p + 4 * i);
    for (i = 0; i < 64; i++) {
        if (i < 16) { f = (b & c) | (~b & d); g = i; }
        else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
        else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) & 15; }
        else { f = c ^ (b | ~d); g = (7 * i) & 15; }
        t = d; d = c; c = b;
        f += a + K[i] + w[g];
        b += (f << R[i]) | (f >> (32 - R[i]));
        a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
}

/* Whole message in one go: full blocks straight from m, then a one or two
 * block tail with 0x80, zeros and the 64-bit little-endian bit length. */
void bc_md5(const uint8_t *m, size_t len, uint8_t out[16])
{
    uint32_t h[4] = { 0x67452301UL, 0xefcdab89UL, 0x98badcfeUL, 0x10325476UL };
    uint8_t tail[128];
    size_t full = len & ~(size_t)63, rest = len - full, tl, i;
    for (i = 0; i < full; i += 64)
        block(h, m + i);
    memset(tail, 0, sizeof tail);
    memcpy(tail, m + full, rest);
    tail[rest] = 0x80;
    tl = rest < 56 ? 64 : 128;
    bc_put_le32(tail + tl - 8, (uint32_t)(len << 3));
    bc_put_le32(tail + tl - 4, (uint32_t)((uint64_t)len >> 29));
    for (i = 0; i < tl; i += 64)
        block(h, tail + i);
    for (i = 0; i < 4; i++)
        bc_put_le32(out + 4 * i, h[i]);
}

/* MD5 of a C string as lowercase hex, the form RFC 2617 digests want */
void bc_md5_hex(const char *text, char out[33])
{
    uint8_t d[16];
    bc_md5((const uint8_t *)text, strlen(text), d);
    bc_hex(out, d, 16);
}

/* One pointer walking the output, on purpose: vbcc (0.9i pre, -O1 and -O2)
 * turned out[2 * i + 1] into out[i + 1] where out was an array inside a
 * struct, so the session token of 1.1.0's Cast stream came out half
 * written. tools/vbcc_check.py looks for that pattern in every build. */
void bc_hex(char *out, const uint8_t *in, size_t n)
{
    static const char hx[] = "0123456789abcdef";
    while (n--) {
        *out++ = hx[*in >> 4];
        *out++ = hx[*in & 15];
        in++;
    }
    *out = 0;
}

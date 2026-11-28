/* bc_types.h - basic types and byte-order helpers.
 *
 * C99 as vbcc accepts it. Buffers are never cast to wider types: the 68000
 * traps on odd addresses, and the C reference must run there too. So every
 * multi-byte value is assembled byte by byte, the honest way.
 */
#ifndef BC_TYPES_H
#define BC_TYPES_H

#include <stddef.h>
#include <stdint.h>

typedef int bc_bool;
#define BC_TRUE  1
#define BC_FALSE 0

/* Big-endian is the 68k's native tongue and the network's; little-endian
 * is for ChaCha20 and friends. Read and write both, alignment-agnostic. */
static uint32_t bc_get_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint32_t bc_get_le32(const uint8_t *p)
{
    return ((uint32_t)p[3] << 24) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[1] << 8) | (uint32_t)p[0];
}

static void bc_put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)v;
}

static void bc_put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;         p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void bc_put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v;
}

/* A byte range that is not owned by the receiver of the call. */
typedef struct bc_span {
    const uint8_t *data;
    size_t len;
} bc_span;

#endif

/* bc_tlv8.c - HomeKit TLV8 codec (as airplay2-sender-cpp's tlv::).
 * The humble packer behind every pairing message: one tag byte, one length
 * byte, then the goods. Tiny, branch-light, and it never writes past cap. */
#include <string.h>
#include "bc_tlv8.h"

/* Point the writer at a fresh buffer: empty, no overflow, ready to roll. */
void bc_tlv_init(bc_tlvw *w, uint8_t *out, size_t cap)
{
    w->out = out;
    w->cap = cap;
    w->len = 0;
    w->overflow = BC_FALSE;
}

/* Append one item, chopped into 255-byte records with the same tag. The
 * do/while makes sure an empty value still writes one record. Out of room?
 * Raise the overflow flag and bail; the caller checks it once at the end. */
void bc_tlv_put(bc_tlvw *w, uint8_t tag, const uint8_t *v, size_t len)
{
    size_t pos = 0;
    do {
        size_t chunk = len - pos > 255 ? 255 : len - pos;
        if (w->len + 2 + chunk > w->cap) {
            w->overflow = BC_TRUE;
            return;
        }
        w->out[w->len++] = tag;
        w->out[w->len++] = (uint8_t)chunk;
        if (chunk)
            memcpy(w->out + w->len, v + pos, chunk);
        w->len += chunk;
        pos += chunk;
    } while (pos < len);
}

void bc_tlv_put_byte(bc_tlvw *w, uint8_t tag, uint8_t v)
{
    bc_tlv_put(w, tag, &v, 1);
}

/* Walk the records, glue the fragments of tag back together. A truncated
 * record ends the walk; the first foreign tag after a hit ends it too. */
long bc_tlv_get(const uint8_t *tlv, size_t len, uint8_t tag, uint8_t *out, size_t cap)
{
    size_t i = 0, n = 0;
    bc_bool found = BC_FALSE;

    while (i + 2 <= len) {
        uint8_t t = tlv[i], l = tlv[i + 1];
        if (i + 2 + l > len)
            break;
        if (t == tag) {
            if (n + l > cap)
                return -1;
            memcpy(out + n, tlv + i + 2, l);
            n += l;
            found = BC_TRUE;
        } else if (found) {
            break;          /* fragments of one value sit back to back: we are done */
        }
        i += 2 + (size_t)l;
    }
    return found ? (long)n : -1;
}

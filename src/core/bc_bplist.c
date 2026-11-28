/* bc_bplist.c - bplist00 builder and reader (see bc_bplist.h).
 * The builder grows a tree in a fixed node pool, numbers it preorder and
 * streams it out; the reader bounds-checks every byte it touches, because
 * a receiver's reply is untrusted input and the 68k has no MMU to save us. */
#include <string.h>
#include "bc_bplist.h"

/* ---- builder: grow the tree ---- */

/* Empty pool, nothing allocated, overflow flag down. */
void bc_plb_init(bc_plb *b, bc_pl_node *nodes, int max)
{
    b->n = nodes;
    b->count = 0;
    b->max = max;
    b->overflow = BC_FALSE;
}

/* Take the next node from the pool and append it to parent's child list
 * (parent's len counts the children). Pool dry: flag overflow, return -1. */
static int add(bc_plb *b, int parent, const char *key, bc_pl_type t)
{
    bc_pl_node *x;
    int id;
    if (b->count >= b->max) {
        b->overflow = BC_TRUE;
        return -1;
    }
    id = b->count++;
    x = &b->n[id];
    memset(x, 0, sizeof *x);
    x->type = t;
    x->key = key;
    x->first = x->last = x->next = -1;
    if (parent >= 0) {
        bc_pl_node *p = &b->n[parent];
        if (p->last >= 0)
            b->n[p->last].next = id;
        else
            p->first = id;
        p->last = id;
        p->len++;
    }
    return id;
}

int bc_plb_dict(bc_plb *b, int parent, const char *key) { return add(b, parent, key, BC_PL_DICT); }
int bc_plb_array(bc_plb *b, int parent, const char *key) { return add(b, parent, key, BC_PL_ARRAY); }

int bc_plb_int(bc_plb *b, int parent, const char *key, int64_t v)
{
    int id = add(b, parent, key, BC_PL_INT);
    if (id >= 0) b->n[id].i = v;
    return id;
}

int bc_plb_bool(bc_plb *b, int parent, const char *key, bc_bool v)
{
    int id = add(b, parent, key, BC_PL_BOOL);
    if (id >= 0) b->n[id].i = v ? 1 : 0;
    return id;
}

int bc_plb_str(bc_plb *b, int parent, const char *key, const char *s)
{
    int id = add(b, parent, key, BC_PL_STR);
    if (id >= 0) { b->n[id].data = (const uint8_t *)s; b->n[id].len = strlen(s); }
    return id;
}

int bc_plb_data(bc_plb *b, int parent, const char *key, const uint8_t *d, size_t len)
{
    int id = add(b, parent, key, BC_PL_DATA);
    if (id >= 0) { b->n[id].data = d; b->n[id].len = len; }
    return id;
}

int bc_plb_real_bits(bc_plb *b, int parent, const char *key, uint32_t hi, uint32_t lo)
{
    int id = add(b, parent, key, BC_PL_REAL);
    if (id >= 0) { b->n[id].real_hi = hi; b->n[id].real_lo = lo; }
    return id;
}

/* Number the objects in the encoder's order: node, then for each child its
 * key string (dicts) and the child. This preorder walk is what makes the
 * output byte-identical to the C++ encoder. */
static uint32_t number(bc_plb *b, int id, uint32_t next)
{
    bc_pl_node *x = &b->n[id];
    int c;
    x->idx = next++;
    for (c = x->first; c >= 0; c = b->n[c].next) {
        if (x->type == BC_PL_DICT)
            b->n[c].key_idx = next++;
        next = number(b, c, next);
    }
    return next;
}

/* Output cursor. len keeps counting past cap so overflow is caught once. */
typedef struct outbuf {
    uint8_t *p;
    size_t cap, len;
    bc_bool overflow;
    uint32_t *offsets;
} outbuf;

/* One byte out, or a quiet note that we ran off the end. */
static void put(outbuf *o, uint8_t v)
{
    if (o->len < o->cap) o->p[o->len] = v;
    else o->overflow = BC_TRUE;
    o->len++;
}

static void put_be(outbuf *o, uint32_t v, int n)
{
    while (n--)
        put(o, (uint8_t)(v >> (8 * n)));
}

/* Integer object in the smallest width that fits: 1, 2, 4 or 8 bytes
 * (markers 0x10..0x13); negatives always take the full 8. */
static void put_int(outbuf *o, int64_t v)
{
    if (v >= 0 && v <= 0xFF) { put(o, 0x10); put(o, (uint8_t)v); }
    else if (v >= 0 && v <= 0xFFFF) { put(o, 0x11); put_be(o, (uint32_t)v, 2); }
    else if (v >= 0 && v <= 0xFFFFFFFFL) { put(o, 0x12); put_be(o, (uint32_t)v, 4); }
    else {
        put(o, 0x13);
        put_be(o, (uint32_t)((uint64_t)v >> 32), 4);
        put_be(o, (uint32_t)v, 4);
    }
}

/* Marker with length in the low nibble; 15 and up goes 0x0F plus an int. */
static void put_marker(outbuf *o, uint8_t marker, size_t len)
{
    if (len < 15) {
        put(o, (uint8_t)(marker | len));
    } else {
        put(o, (uint8_t)(marker | 0x0F));
        put_int(o, (int64_t)len);
    }
}

/* A dict key string (0x50 ASCII), offset recorded under its own object number. */
static void emit_str(outbuf *o, uint32_t idx, const uint8_t *s, size_t len)
{
    o->offsets[idx] = (uint32_t)o->len;
    put_marker(o, 0x50, len);
    while (len--)
        put(o, *s++);
}

/* Write one node, then recurse: for dicts each child's key goes out right
 * before the child, exactly matching the numbering done by number(). */
static void emit(bc_plb *b, outbuf *o, int id)
{
    bc_pl_node *x = &b->n[id];
    size_t i;
    int c;

    o->offsets[x->idx] = (uint32_t)o->len;
    switch (x->type) {
    case BC_PL_BOOL: put(o, x->i ? 0x09 : 0x08); break;
    case BC_PL_INT: put_int(o, x->i); break;
    case BC_PL_REAL: put(o, 0x23); put_be(o, x->real_hi, 4); put_be(o, x->real_lo, 4); break;
    case BC_PL_STR:
        put_marker(o, 0x50, x->len);
        for (i = 0; i < x->len; i++) put(o, x->data[i]);
        break;
    case BC_PL_DATA:
        put_marker(o, 0x40, x->len);
        for (i = 0; i < x->len; i++) put(o, x->data[i]);
        break;
    case BC_PL_ARRAY:
        put_marker(o, 0xA0, x->len);
        for (c = x->first; c >= 0; c = b->n[c].next) put_be(o, b->n[c].idx, 4);
        break;
    case BC_PL_DICT:
        put_marker(o, 0xD0, x->len);
        for (c = x->first; c >= 0; c = b->n[c].next) put_be(o, b->n[c].key_idx, 4);
        for (c = x->first; c >= 0; c = b->n[c].next) put_be(o, b->n[c].idx, 4);
        break;
    default: break;
    }
    for (c = x->first; c >= 0; c = b->n[c].next) {
        if (x->type == BC_PL_DICT) {
            const char *k = b->n[c].key ? b->n[c].key : "";
            emit_str(o, b->n[c].key_idx, (const uint8_t *)k, strlen(k));
        }
        emit(b, o, c);
    }
}

/* The full show: "bplist00" magic, the objects, the offset table, then the
 * 32-byte trailer (6 pad bytes, offset and ref size 4, object count, root 0,
 * table offset). At most 256 objects; anything bigger is refused. */
size_t bc_plb_encode(bc_plb *b, uint8_t *out, size_t cap)
{
    uint32_t offsets[256], total, i;
    outbuf o;

    if (b->overflow || b->count == 0)
        return 0;
    total = number(b, 0, 0);
    if (total > 256)
        return 0;
    o.p = out; o.cap = cap; o.len = 0; o.overflow = BC_FALSE; o.offsets = offsets;
    for (i = 0; i < 8; i++)
        put(&o, (uint8_t)"bplist00"[i]);
    emit(b, &o, 0);
    {
        uint32_t table = (uint32_t)o.len;
        for (i = 0; i < total; i++)
            put_be(&o, offsets[i], 4);
        for (i = 0; i < 6; i++) put(&o, 0);
        put(&o, 4);                       /* offset size */
        put(&o, 4);                       /* ref size */
        put_be(&o, 0, 4); put_be(&o, total, 4);
        put_be(&o, 0, 4); put_be(&o, 0, 4);
        put_be(&o, 0, 4); put_be(&o, table, 4);
    }
    return o.overflow ? 0 : o.len;
}

/* ---- reader: trust nothing, check everything ---- */

/* Bounds-checked big-endian read of n bytes (1..8) into 32 bits; -1 when
 * it would run off the end or a 64-bit value does not fit. */
static int read_be(const bc_plr *r, size_t at, int n, uint32_t *v)
{
    uint32_t x = 0;
    int i;
    if (at > r->len || (size_t)n > r->len - at)
        return -1;
    for (i = 0; i < n; i++) {
        if (n == 8 && i < 4) {          /* upper half of 64-bit fields must be 0: 32-bit shop */
            if (r->d[at + i]) return -1;
            continue;
        }
        x = (x << 8) | r->d[at + i];
    }
    *v = x;
    return 0;
}

/* Offset and ref sizes the format allows. */
static bc_bool valid_size(uint8_t s) { return s == 1 || s == 2 || s == 4 || s == 8; }

/* Check the magic, parse the 32-byte trailer and sanity-check it: legal
 * sizes, root object 0, and an offset table that fits inside the buffer. */
int bc_plr_init(bc_plr *r, const uint8_t *d, size_t len)
{
    size_t tr;
    uint32_t top;
    r->d = d;
    r->len = len;
    if (len < 40 || memcmp(d, "bplist00", 8))
        return -1;
    tr = len - 32;
    r->off_size = d[tr + 6];
    r->ref_size = d[tr + 7];
    if (!valid_size(r->off_size) || !valid_size(r->ref_size))
        return -1;
    if (read_be(r, tr + 8, 8, &r->count) || read_be(r, tr + 16, 8, &top) ||
        read_be(r, tr + 24, 8, &r->off_table))
        return -1;
    if (top != 0 || r->off_table > len || r->count > len ||
        r->count > (len - r->off_table) / r->off_size)
        return -1;
    return 0;
}

/* Position of an object's marker, or 0 on error (0 is never valid: header).
 * Offsets below 8 would point into the magic and are rejected too. */
static size_t obj_pos(const bc_plr *r, uint32_t obj)
{
    uint32_t off;
    if (obj >= r->count || read_be(r, r->off_table + (size_t)obj * r->off_size, r->off_size, &off))
        return 0;
    if (off < 8 || off >= r->len)
        return 0;
    return off;
}

/* Count after a marker with low nibble; advances *pos. -1 on error. */
static long read_count(const bc_plr *r, size_t *pos, uint8_t lo)
{
    uint32_t c;
    int n;
    if (lo != 0x0F)
        return lo;
    if (*pos >= r->len || (r->d[*pos] & 0xF0) != 0x10)
        return -1;
    n = 1 << (r->d[*pos] & 0x0F);
    (*pos)++;
    if (n > 8 || read_be(r, *pos, n, &c))
        return -1;
    *pos += (size_t)n;
    return (long)c;
}

/* Decode the type from the marker's high nibble (bools are 0x08/0x09). */
bc_pl_type bc_plr_type(const bc_plr *r, uint32_t obj)
{
    size_t p = obj_pos(r, obj);
    uint8_t m;
    if (!p) return BC_PL_INVALID;
    m = r->d[p];
    switch (m & 0xF0) {
    case 0x00: return (m == 0x08 || m == 0x09) ? BC_PL_BOOL : BC_PL_INVALID;
    case 0x10: return BC_PL_INT;
    case 0x20: return BC_PL_REAL;
    case 0x40: return BC_PL_DATA;
    case 0x50: return BC_PL_STR;
    case 0xA0: return BC_PL_ARRAY;
    case 0xD0: return BC_PL_DICT;
    default: return BC_PL_INVALID;
    }
}

/* Point at the payload of a DATA or STR object, no copy, length checked. */
int bc_plr_bytes(const bc_plr *r, uint32_t obj, const uint8_t **ptr, size_t *len)
{
    size_t p = obj_pos(r, obj);
    long c;
    if (!p || ((r->d[p] & 0xF0) != 0x40 && (r->d[p] & 0xF0) != 0x50))
        return -1;
    {
        size_t q = p + 1;
        c = read_count(r, &q, (uint8_t)(r->d[p] & 0x0F));
        if (c < 0 || q > r->len || (size_t)c > r->len - q)
            return -1;
        *ptr = r->d + q;
        *len = (size_t)c;
    }
    return 0;
}

/* INT (1..8 bytes big-endian) or BOOL (as 0/1) into *v. */
int bc_plr_int(const bc_plr *r, uint32_t obj, int64_t *v)
{
    size_t p = obj_pos(r, obj);
    uint8_t m;
    int n, i;
    uint64_t x = 0;
    if (!p) return -1;
    m = r->d[p];
    if (m == 0x08 || m == 0x09) { *v = m == 0x09; return 0; }
    if ((m & 0xF0) != 0x10) return -1;
    n = 1 << (m & 0x0F);
    if (n > 8 || p + 1 + (size_t)n > r->len) return -1;
    for (i = 0; i < n; i++)
        x = (x << 8) | r->d[p + 1 + i];
    *v = (int64_t)x;
    return 0;
}

/* Open an array (0xA0) or dict (0xD0): element count, and *refs set to the
 * first ref. A dict holds count key refs, then count value refs; the whole
 * ref block must fit in the buffer. */
static long container(const bc_plr *r, uint32_t obj, uint8_t want, size_t *refs)
{
    size_t p = obj_pos(r, obj);
    long c;
    if (!p || (r->d[p] & 0xF0) != want)
        return -1;
    *refs = p + 1;
    c = read_count(r, refs, (uint8_t)(r->d[p] & 0x0F));
    if (c < 0 || (uint32_t)c > r->count)
        return -1;
    if (*refs > r->len || (size_t)c * r->ref_size * (want == 0xD0 ? 2 : 1) > r->len - *refs)
        return -1;
    return c;
}

long bc_plr_array_count(const bc_plr *r, uint32_t arr)
{
    size_t refs;
    return container(r, arr, 0xA0, &refs);
}

long bc_plr_array_get(const bc_plr *r, uint32_t arr, uint32_t i)
{
    size_t refs;
    uint32_t v;
    long c = container(r, arr, 0xA0, &refs);
    if (c < 0 || i >= (uint32_t)c || read_be(r, refs + (size_t)i * r->ref_size, r->ref_size, &v))
        return -1;
    return (long)v;
}

/* Linear scan over the keys; dicts from receivers are small, no hashing needed. */
long bc_plr_dict_get(const bc_plr *r, uint32_t dict, const char *key)
{
    size_t refs, klen = strlen(key);
    long c = container(r, dict, 0xD0, &refs), i;
    for (i = 0; i < c; i++) {
        uint32_t kr, vr;
        const uint8_t *kp;
        size_t kl;
        if (read_be(r, refs + (size_t)i * r->ref_size, r->ref_size, &kr))
            return -1;
        if (bc_plr_bytes(r, kr, &kp, &kl) == 0 && kl == klen && memcmp(kp, key, kl) == 0) {
            if (read_be(r, refs + (size_t)(c + i) * r->ref_size, r->ref_size, &vr))
                return -1;
            return (long)vr;
        }
    }
    return -1;
}

int bc_plr_get_int(const bc_plr *r, uint32_t dict, const char *key, int64_t *v)
{
    long o = bc_plr_dict_get(r, dict, key);
    return o < 0 ? -1 : bc_plr_int(r, (uint32_t)o, v);
}

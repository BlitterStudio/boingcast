/* bc_bplist.h - binary plist (bplist00): a small builder whose output is
 * byte-identical to airplay2-sender-cpp's encoder (preorder object table,
 * 4-byte refs and offsets), and a reader that works on the raw bytes
 * without allocating. Reals are carried as raw IEEE-754 bits: no FPU, no
 * float library, no problem. Apple's favourite envelope, folded by hand. */
#ifndef BC_BPLIST_H
#define BC_BPLIST_H

#include "bc_types.h"

/* Object kinds we speak; INVALID is what the reader says to garbage. */
typedef enum bc_pl_type {
    BC_PL_BOOL, BC_PL_INT, BC_PL_REAL, BC_PL_STR, BC_PL_DATA, BC_PL_ARRAY,
    BC_PL_DICT, BC_PL_INVALID
} bc_pl_type;

/* One builder node, linked into its parent's child list by index. */
typedef struct bc_pl_node {
    bc_pl_type type;
    const char *key;            /* when the parent is a dict */
    const uint8_t *data;        /* STR, DATA (not copied: must outlive encode) */
    size_t len;
    int64_t i;                  /* INT, BOOL */
    uint32_t real_hi, real_lo;  /* REAL: IEEE-754 double bits */
    int first, last, next;      /* children: first/last child, next sibling */
    uint32_t idx, key_idx;      /* object numbers, set while encoding */
} bc_pl_node;

/* Builder: a caller-owned node pool, no malloc on the way. */
typedef struct bc_plb {
    bc_pl_node *n;
    int count, max;
    bc_bool overflow;
} bc_plb;

void bc_plb_init(bc_plb *b, bc_pl_node *nodes, int max);
/* parent -1 creates the root. key is required when parent is a dict. Each
 * returns the node index, or -1 when the pool is full. */
int bc_plb_dict(bc_plb *b, int parent, const char *key);
int bc_plb_array(bc_plb *b, int parent, const char *key);
int bc_plb_int(bc_plb *b, int parent, const char *key, int64_t v);
int bc_plb_bool(bc_plb *b, int parent, const char *key, bc_bool v);
int bc_plb_str(bc_plb *b, int parent, const char *key, const char *s);
int bc_plb_data(bc_plb *b, int parent, const char *key, const uint8_t *d, size_t len);
int bc_plb_real_bits(bc_plb *b, int parent, const char *key, uint32_t hi, uint32_t lo);
/* Encode the tree rooted at node 0. Returns the length, 0 on overflow. */
size_t bc_plb_encode(bc_plb *b, uint8_t *out, size_t cap);

/* Reader. Objects are addressed by their table index (the root is 0).
 * Zero-copy: it only ever peeks at the caller's bytes. */
typedef struct bc_plr {
    const uint8_t *d;
    size_t len;
    uint8_t off_size, ref_size;
    uint32_t count, off_table;
} bc_plr;

int bc_plr_init(bc_plr *r, const uint8_t *d, size_t len);   /* 0 if valid */
bc_pl_type bc_plr_type(const bc_plr *r, uint32_t obj);
/* Dict lookup by ASCII key: the value's index, or -1. */
long bc_plr_dict_get(const bc_plr *r, uint32_t dict, const char *key);
/* Array element count (-1 if not an array) and element i. */
long bc_plr_array_count(const bc_plr *r, uint32_t arr);
long bc_plr_array_get(const bc_plr *r, uint32_t arr, uint32_t i);
int bc_plr_int(const bc_plr *r, uint32_t obj, int64_t *v);       /* INT or BOOL */
int bc_plr_bytes(const bc_plr *r, uint32_t obj, const uint8_t **p, size_t *len); /* STR, DATA */
/* Dict path helpers: 0 on success. */
int bc_plr_get_int(const bc_plr *r, uint32_t dict, const char *key, int64_t *v);

#endif

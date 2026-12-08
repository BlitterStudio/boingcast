/* bc_zz9k.c - the ZZ9000 through zz9k.library. See bc_zz9k.h.
 *
 * Written from the ZZ9000 SDK's documentation. The structures, constants
 * and library offsets below follow the SDK's MIT-licensed headers
 * (sdk/include/zz9k/abi.h, crypto.h, sdk/host/include/zz9k/host.h,
 * sdk/amiga/fd/zz9k_lib.fd; Copyright (C) 2024-2026 Dimitris Panokostas /
 * BlitterStudio and contributors; licenses/THIRD-PARTY-NOTICES.txt). The
 * library itself is opened with OpenLibrary() and called through those
 * documented interfaces only. */
#include <string.h>
#include <stdio.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <libraries/configvars.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/expansion.h>

#include "bc_zz9k.h"
#include "../../crypto/bc_zzcrypto.h"
#include "../../crypto/bc_crypto_ref.h"

/* ---- from the SDK headers (MIT) ---- */

#define ZZ9K_CAP_CRYPTO                     (1UL << 8)
#define ZZ9K_CAP_AUDIO_FABRIC               (1UL << 27)
#define ZZ9K_SERVICE_AUDIO                  0x0500UL
#define ZZ9K_SERVICE_CRYPTO                 0x0800UL
#define ZZ9K_SERVICE_FLAG_CRYPTO_X25519     (1UL << 16)
#define ZZ9K_SERVICE_FLAG_CRYPTO_MODPOW     (1UL << 22)
#define ZZ9K_SERVICE_FLAG_AUDIO_FABRIC_RATE (1UL << 23)
#define ZZ9K_ALLOC_HOST_WINDOW              (1UL << 0)
#define ZZ9K_ENTRY_INLINE_PAYLOAD           (1U << 0)
#define ZZ9K_CRYPTO_KX_X25519               1UL
#define ZZ9K_STATUS_TIMEOUT                 7
#define ZZ9K_STATUS_IO_ERROR                9
#define ZZ9K_INVALID_HANDLE                 0xffffffffUL
#define ZZ9K_STATUS_UNSUPPORTED             3
#define ZZ9K_MNT_MANUFACTURER               0x6d6e
#define ZZ9K_PRODUCT_Z2                     3
#define ZZ9K_PRODUCT_Z3                     4
#define ZZ9K_DEFAULT_TIMEOUT_TICKS          250UL
/* library revisions that bring what we call */
#define REV_AEAD    9
#define REV_KX      23
#define REV_ALLOC   26
#define REV_MODPOW  45

typedef struct {
    ULONG magic;
    UWORD abi_major, abi_minor;
    ULONG capability_bits, max_inline_payload, max_shared_buffers, max_surfaces;
    ULONG firmware_version, request_ring_entries, completion_ring_entries;
    ULONG host_window_heap_size;
    ULONG reserved[5];
} ZZ9KCaps;

typedef struct {
    ULONG service_id, version, capability_bits, flags, opcode_base, opcode_count;
    ULONG max_inline_payload;
    char name[21];
} ZZ9KServiceInfo;

typedef struct {
    ULONG request_id;
    UWORD opcode, status, flags, payload_len;
    ULONG user_cookie;
    UBYTE payload[48];
} ZZ9KMailboxEntry;

typedef struct {
    ULONG handle;
    volatile void *data;
    ULONG length;
} ZZ9KSharedBuffer;

typedef struct {
    ULONG src_handle, src_offset, src_length, dst_handle, dst_offset;
    ULONG aad_handle, aad_offset, aad_length, key_handle, key_offset;
    ULONG nonce_handle, flags;
} ZZ9KCryptoAeadDesc;

typedef struct {
    ULONG scalar_handle, scalar_offset, point_handle, point_offset;
    ULONG dst_handle, dst_offset, algorithm, flags;
} ZZ9KCryptoKxDesc;

typedef struct {
    ULONG base_handle, base_offset, exp_handle, exp_offset, exp_length;
    ULONG mod_handle, mod_offset, mod_length, dst_handle, dst_offset, flags;
} ZZ9KCryptoModPowDesc;

typedef struct {
    ULONG bytes_written, algorithm, flags;
} ZZ9KCryptoResult;

/* zz9k.library as vbcc inline stubs: straight jsr through the LVO */
static LONG zz_QueryCaps(__reg("a6") struct Library *b, __reg("a0") ZZ9KCaps *c) = "\tjsr\t-30(a6)";
static LONG zz_QueryService(__reg("a6") struct Library *b, __reg("d0") ULONG id,
                            __reg("a0") ZZ9KServiceInfo *s) = "\tjsr\t-36(a6)";
static LONG zz_Call(__reg("a6") struct Library *b, __reg("a0") ZZ9KMailboxEntry *req,
                    __reg("a1") ZZ9KMailboxEntry *reply, __reg("d0") ULONG ticks) = "\tjsr\t-48(a6)";
static LONG zz_AllocShared(__reg("a6") struct Library *b, __reg("d0") ULONG len, __reg("d1") ULONG align,
                           __reg("d2") ULONG flags, __reg("a0") ZZ9KSharedBuffer *buf) = "\tjsr\t-72(a6)";
static LONG zz_FreeShared(__reg("a6") struct Library *b, __reg("d0") ULONG handle) = "\tjsr\t-78(a6)";
static LONG zz_CryptoAead(__reg("a6") struct Library *b, __reg("a0") const ZZ9KCryptoAeadDesc *d,
                          __reg("a1") ZZ9KCryptoResult *r) = "\tjsr\t-192(a6)";
static LONG zz_CryptoKeyExchange(__reg("a6") struct Library *b, __reg("a0") const ZZ9KCryptoKxDesc *d,
                                 __reg("a1") ZZ9KCryptoResult *r) = "\tjsr\t-288(a6)";
static LONG zz_CryptoModPow(__reg("a6") struct Library *b, __reg("a0") const ZZ9KCryptoModPowDesc *d,
                            __reg("a1") ZZ9KCryptoResult *r) = "\tjsr\t-390(a6)";

/* ---- crypto ---- */

/* the shared buffer: the AEAD reads its nonce from offset 0 of the nonce
 * buffer (its descriptor has no nonce offset), so the nonce sits first */
#define B_NONCE 0
#define B_KEY   16
#define B_AAD   48
#define B_AADMAX 64
#define B_SC    112
#define B_PT    144
#define B_KDST  176
#define B_BASE  256
#define B_MOD   640
#define B_EXP   1024
#define B_EXPMAX 136
#define B_PDST  1216
#define B_PAIR  1600        /* all the pairing needs: a Zorro II card gets no more */
#define B_DATA  1600        /* a packet in ... */
#define B_DATAMAX 1520
#define B_OUT   3136        /* ... and sealed out, tag behind it: not in place */
#define B_FULL  4672
/* A Zorro II card has 16 KiB of shared memory for all its clients (80 KiB
 * with 8 MB mapped), and the stream's seal loses its race there anyway:
 * only the pairing part then. */
static struct ConfigDev *find_board(void);
#define SMALL_HEAP 65536UL

static struct Library *cbase;          /* the library, for the crypto */
static ZZ9KSharedBuffer sb;
static bc_bool sb_ok, timed_out;
static ULONG sb_size;
static struct Task *owner;             /* the task that may use the buffer */
static bc_zz zz;
static char cname[48], cnote[176];

static volatile UBYTE *at(ULONG off) { return (volatile UBYTE *)sb.data + off; }

/* Over the bus in whole longs (every offset here is a multiple of four):
 * a byte store is a Zorro cycle of its own. */
static void put(ULONG off, const void *src, size_t n)
{
    volatile ULONG *d = (volatile ULONG *)at(off);
    const UBYTE *s = (const UBYTE *)src;
    for (; n >= 4; n -= 4, s += 4)
        *d++ = (ULONG)s[0] << 24 | (ULONG)s[1] << 16 | (ULONG)s[2] << 8 | s[3];
    if (n) {
        ULONG v = 0;
        size_t i;
        for (i = 0; i < n; i++) v |= (ULONG)s[i] << (24 - 8 * i);
        *d = v;
    }
}

static void get(void *dst, ULONG off, size_t n)
{
    const volatile ULONG *s = (const volatile ULONG *)at(off);
    UBYTE *d = (UBYTE *)dst;
    for (; n >= 4; n -= 4, d += 4) {
        ULONG v = *s++;
        d[0] = (UBYTE)(v >> 24); d[1] = (UBYTE)(v >> 16); d[2] = (UBYTE)(v >> 8); d[3] = (UBYTE)v;
    }
    if (n) {
        ULONG v = *s;
        size_t i;
        for (i = 0; i < n; i++) d[i] = (UBYTE)(v >> (24 - 8 * i));
    }
}

/* the card reads what the 68k wrote, and the 68k what the card wrote:
 * the cache must not stand in between */
static void to_card(ULONG off, size_t n) { CacheClearE((APTR)at(off), n, CACRF_ClearD); }
static void from_card(ULONG off, size_t n) { CacheClearE((APTR)at(off), n, CACRF_ClearD); }

static void wipe(ULONG off, size_t n)
{
    volatile ULONG *p = (volatile ULONG *)at(off);
    for (n = (n + 3) / 4; n; n--) *p++ = 0;
}

static bc_bool mine(void) { return FindTask(NULL) == owner; }

/* A request the card did not answer in time may still be answered later,
 * into this buffer: it is then never given back (the library frees it with
 * the last close), so no other client can be handed that memory. */
static int done(LONG st)
{
    if (st == ZZ9K_STATUS_TIMEOUT) timed_out = BC_TRUE;
    return (int)st;
}

static int op_x25519(void *ctx, uint8_t out[32], const uint8_t scalar[32], const uint8_t point[32])
{
    ZZ9KCryptoKxDesc d;
    ZZ9KCryptoResult r;
    LONG st;
    (void)ctx;
    if (!mine()) return BC_ZZS_DECLINE;
    put(B_SC, scalar, 32);
    put(B_PT, point, 32);
    to_card(B_SC, B_BASE - B_SC);
    memset(&d, 0, sizeof d);
    d.scalar_handle = d.point_handle = d.dst_handle = sb.handle;
    d.scalar_offset = B_SC;
    d.point_offset = B_PT;
    d.dst_offset = B_KDST;
    d.algorithm = ZZ9K_CRYPTO_KX_X25519;
    r.bytes_written = 0;
    st = zz_CryptoKeyExchange(cbase, &d, &r);
    if (st == 0 && r.bytes_written != 32) st = ZZ9K_STATUS_IO_ERROR;
    if (st == 0) {
        from_card(B_KDST, 32);
        get(out, B_KDST, 32);
    }
    wipe(B_SC, B_BASE - B_SC);
    to_card(B_SC, B_BASE - B_SC);
    return done(st);
}

static int op_modpow(void *ctx, uint8_t *out, const uint8_t *base, const uint8_t *e, size_t e_len,
                     const uint8_t *m, size_t m_len)
{
    ZZ9KCryptoModPowDesc d;
    ZZ9KCryptoResult r;
    LONG st;
    (void)ctx;
    if (!mine() || m_len != 384 || e_len < 1 || e_len > B_EXPMAX) return BC_ZZS_DECLINE;
    put(B_BASE, base, 384);
    put(B_MOD, m, 384);
    put(B_EXP, e, e_len);
    to_card(B_BASE, B_PAIR - B_BASE);
    memset(&d, 0, sizeof d);
    d.base_handle = d.exp_handle = d.mod_handle = d.dst_handle = sb.handle;
    d.base_offset = B_BASE;
    d.exp_offset = B_EXP;
    d.exp_length = e_len;
    d.mod_offset = B_MOD;
    d.mod_length = 384;
    d.dst_offset = B_PDST;
    r.bytes_written = 0;
    st = zz_CryptoModPow(cbase, &d, &r);
    if (st == 0 && r.bytes_written != 384) st = ZZ9K_STATUS_IO_ERROR;
    if (st == 0) {
        from_card(B_PDST, 384);
        get(out, B_PDST, 384);
    }
    wipe(B_BASE, B_PAIR - B_BASE);
    to_card(B_BASE, B_PAIR - B_BASE);
    return done(st);
}

/* ChaCha20-Poly1305: ciphertext over the data, the tag right after it */
static int op_seal(void *ctx, const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad,
                   size_t aad_len, uint8_t *data, size_t len, uint8_t tag[16])
{
    ZZ9KCryptoAeadDesc d;
    ZZ9KCryptoResult r;
    LONG st;
    (void)ctx;
    if (!mine() || sb_size < B_FULL || !len || len > B_DATAMAX - 16 || !aad_len || aad_len > B_AADMAX)
        return BC_ZZS_DECLINE;
    put(B_NONCE, nonce, 12);
    put(B_KEY, key, 32);
    put(B_AAD, aad, aad_len);
    put(B_DATA, data, len);
    to_card(0, B_SC);
    to_card(B_DATA, len);
    memset(&d, 0, sizeof d);
    d.src_handle = d.dst_handle = d.aad_handle = d.key_handle = d.nonce_handle = sb.handle;
    d.src_offset = B_DATA;
    d.dst_offset = B_OUT;
    d.src_length = len;
    d.aad_offset = B_AAD;
    d.aad_length = aad_len;
    d.key_offset = B_KEY;
    r.bytes_written = 0;
    st = zz_CryptoAead(cbase, &d, &r);       /* flags 0: seal, ChaCha20-Poly1305 */
    if (st == 0 && r.bytes_written != len + 16) st = ZZ9K_STATUS_IO_ERROR;
    if (st == 0) {
        from_card(B_OUT, len + 16);
        if (len & 3) {                      /* the tag does not start on a long */
            UBYTE t[20];
            get(data, B_OUT, len & ~3UL);
            get(t, B_OUT + (len & ~3UL), (len & 3) + 16);
            memcpy(data + (len & ~3UL), t, len & 3);
            memcpy(tag, t + (len & 3), 16);
        } else {
            get(data, B_OUT, len);
            get(tag, B_OUT + len, 16);
        }
    }
    wipe(B_KEY, 32);
    to_card(B_KEY, 32);
    return done(st);
}

/* before a busy card is asked again: a tenth of a second */
static void op_pause(void *ctx)
{
    (void)ctx;
    Delay(5);
}

static void crypto_close(void)
{
    if (sb_ok) {
        wipe(0, sb_size);
        to_card(0, sb_size);
        if (!timed_out) zz_FreeShared(cbase, sb.handle);
        sb_ok = BC_FALSE;
    }
    if (cbase) {
        CloseLibrary(cbase);
        cbase = NULL;
    }
}

bc_bool bc_zz9k_attach(bc_kernels *k, uint64_t (*now_us)(void *), void *ctx)
{
    ZZ9KCaps caps;
    ZZ9KServiceInfo si;
    bc_zz_ops ops;
    UWORD rev;
    LONG st;
    char v[4];

    cname[0] = cnote[0] = 0;
    if (GetVar((STRPTR)"BoingCast/NoZZ9000", (STRPTR)v, sizeof v, GVF_GLOBAL_ONLY) >= 0)
        return BC_FALSE;
    cbase = OpenLibrary((STRPTR)"zz9k.library", 2);
    if (!cbase)
        return BC_FALSE;
    /* a later major version has all of it, whatever its revision says */
    rev = cbase->lib_Version > 2 ? 0xFFFF : cbase->lib_Revision;
    memset(&caps, 0, sizeof caps);
    memset(&si, 0, sizeof si);
    if (zz_QueryCaps(cbase, &caps) != 0 || !(caps.capability_bits & ZZ9K_CAP_CRYPTO) || rev < REV_AEAD ||
        zz_QueryService(cbase, ZZ9K_SERVICE_CRYPTO, &si) != 0) {
        strcpy(cnote, !(caps.capability_bits & ZZ9K_CAP_CRYPTO) ? "ZZ9000: firmware without the crypto service" :
               rev < REV_AEAD ? "ZZ9000: zz9k.library too old for the crypto" : "ZZ9000: the crypto service does not answer");
        crypto_close();
        return BC_FALSE;
    }
    memset(&sb, 0, sizeof sb);
    sb.handle = ZZ9K_INVALID_HANDLE;
    timed_out = BC_FALSE;
    {   /* by the bus: what a Zorro III card reports as its window is not written down */
        struct ConfigDev *cd = find_board();
        bc_bool z2 = cd && cd->cd_Rom.er_Product == ZZ9K_PRODUCT_Z2;
        sb_size = z2 && caps.host_window_heap_size < SMALL_HEAP ? B_PAIR : B_FULL;
    }
    st = zz_AllocShared(cbase, sb_size, 16, rev >= REV_ALLOC ? ZZ9K_ALLOC_HOST_WINDOW : 0, &sb);
    if (st != 0 || !sb.data || sb.length < sb_size) {
        strcpy(cnote, "ZZ9000: no shared buffer for the crypto");
        if (st == 0 && sb.handle != ZZ9K_INVALID_HANDLE) zz_FreeShared(cbase, sb.handle);
        crypto_close();
        return BC_FALSE;
    }
    sb_ok = BC_TRUE;
    owner = FindTask(NULL);
    memset(&ops, 0, sizeof ops);
    if (rev >= REV_KX && (si.flags & ZZ9K_SERVICE_FLAG_CRYPTO_X25519)) ops.x25519 = op_x25519;
    if (rev >= REV_MODPOW && (si.flags & ZZ9K_SERVICE_FLAG_CRYPTO_MODPOW)) ops.modpow = op_modpow;
    if (sb_size >= B_FULL) ops.seal = op_seal;
    ops.pause = op_pause;
    if (!bc_zz_attach(&zz, k, &ops, now_us, ctx)) {
        sprintf(cnote, "%.170s", zz.note);
        bc_zz_detach(&zz, k);
        crypto_close();
        return BC_FALSE;
    }
    sprintf(cnote, "%.170s", zz.note);
    sprintf(cname, "ZZ9000 (zz9k.library %u.%u)", (unsigned)cbase->lib_Version, (unsigned)cbase->lib_Revision);
    return BC_TRUE;
}

void bc_zz9k_detach(bc_kernels *k)
{
    bc_zz_detach(&zz, k);
    crypto_close();
    cname[0] = 0;
}

const char *bc_zz9k_name(void) { return cname; }
const char *bc_zz9k_note(void) { return cnote; }
int bc_zz9k_use(void) { return cname[0] ? bc_zz_use(&zz) : 0; }

/* ---- audio ---- */

/* The audio fabric with rate conversion: the capability bit and the
 * service flag, nothing else is asked of the card. */
static bc_bool fabric_ok(struct Library *b)
{
    ZZ9KCaps caps;
    ZZ9KServiceInfo si;
    memset(&caps, 0, sizeof caps);
    memset(&si, 0, sizeof si);
    return zz_QueryCaps(b, &caps) == 0 && (caps.capability_bits & ZZ9K_CAP_AUDIO_FABRIC) &&
           zz_QueryService(b, ZZ9K_SERVICE_AUDIO, &si) == 0 && (si.flags & ZZ9K_SERVICE_FLAG_AUDIO_FABRIC_RATE);
}

/* asked once per run: a card does not come and go, and the question
 * costs two mailbox trips (and a look on disk when there is no library) */
bc_bool bc_zzax_present(void)
{
    static int known = -1;
    if (known < 0) {
        /* through the crypto's library base when this task holds one: the
         * library gives a task's shared buffers back when that task closes
         * it, and whether an inner close counts is not written down */
        if (cbase && mine()) {
            known = fabric_ok(cbase);
        } else {
            struct Library *b = OpenLibrary((STRPTR)"zz9k.library", 2);
            known = b && fabric_ok(b);
            if (b) CloseLibrary(b);
        }
    }
    return (bc_bool)known;
}

/* the board: Zorro III first, then Zorro II */
static struct ConfigDev *find_board(void)
{
    struct Library *ExpansionBase = OpenLibrary((STRPTR)"expansion.library", 37);
    struct ConfigDev *cd = NULL;
    if (!ExpansionBase) return NULL;
    cd = FindConfigDev(NULL, ZZ9K_MNT_MANUFACTURER, ZZ9K_PRODUCT_Z3);
    if (!cd) cd = FindConfigDev(NULL, ZZ9K_MNT_MANUFACTURER, ZZ9K_PRODUCT_Z2);
    CloseLibrary(ExpansionBase);            /* the ConfigDev list stays */
    return cd;
}

/* one mailbox trip for bc_zzring_lease; a release must not hold up the
 * way out for long */
static int call(void *ctx, unsigned op, const uint8_t payload[BC_ZZ_PAYLOAD], uint8_t result[BC_ZZ_PAYLOAD])
{
    struct Library *b = (struct Library *)ctx;
    ZZ9KMailboxEntry req, reply;
    LONG st;
    memset(&req, 0, sizeof req);
    memset(&reply, 0, sizeof reply);
    req.opcode = (UWORD)op;
    req.flags = ZZ9K_ENTRY_INLINE_PAYLOAD;
    req.payload_len = BC_ZZ_PAYLOAD;
    memcpy(req.payload, payload, BC_ZZ_PAYLOAD);
    st = zz_Call(b, &req, &reply, op == BC_ZZ_OP_RING_RELEASE ? 50UL : ZZ9K_DEFAULT_TIMEOUT_TICKS);
    /* the grant is judged by its content (bc_zzring_grant), not by the
     * reply's header words */
    if (st == 0 && op == BC_ZZ_OP_RING_ACQUIRE) {
        memcpy(result, reply.payload, BC_ZZ_PAYLOAD);
        if (reply.payload_len < BC_ZZ_PAYLOAD) return BC_ZZ_S_BADREPLY;    /* not a whole grant */
    }
    return (int)st;
}

static void sync(void *ctx, volatile void *p, uint32_t n, int dir)
{
    (void)ctx; (void)dir;
    CacheClearE((APTR)p, n, CACRF_ClearD);
}

int bc_zzax_open(bc_zzax *a, char *err, size_t errcap)
{
    struct ConfigDev *cd;
    const char *why = "ZZ9000AX not available";
    int rc = BC_ZZ_LEASE_NONE;

    if (!a->base) {                         /* the first time; a retry finds it all there */
        memset(a, 0, sizeof *a);
        a->base = OpenLibrary((STRPTR)"zz9k.library", 2);
        if (!a->base) { why = "no zz9k.library"; goto fail; }
        if (!fabric_ok(a->base)) { why = "ZZ9000AX firmware too old"; goto fail; }
        cd = find_board();
        if (!cd) { why = "no ZZ9000 board"; goto fail; }
        a->board = (volatile UBYTE *)cd->cd_BoardAddr;
        a->board_size = (uint32_t)cd->cd_BoardSize;
    }
    rc = bc_zzring_lease(&a->g, call, a->base, a->board_size, 44100, &why);
    if (rc == BC_ZZ_LEASE_OK) {
        a->leased = BC_TRUE;
        bc_zzring_init(&a->r, a->board, &a->g, sync, NULL);
        return rc;
    }
fail:
    if (errcap) {
        strncpy(err, why, errcap - 1);
        err[errcap - 1] = 0;
    }
    if (rc != BC_ZZ_LEASE_BUSY) bc_zzax_close(a);
    return rc;
}

void bc_zzax_drop(bc_zzax *a)
{
    if (a->leased) {
        bc_zzring_release(&a->g, call, a->base);    /* harmless if the lease is gone already */
        a->leased = BC_FALSE;
    }
}

void bc_zzax_close(bc_zzax *a)
{
    bc_zzax_drop(a);
    if (a->base) {
        CloseLibrary(a->base);
        a->base = NULL;
    }
}

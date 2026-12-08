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

#define ZZ9K_ABI_MAGIC                      0x5a5a394bUL
#define ZZ9K_CAP_CRYPTO                     (1UL << 8)
#define ZZ9K_CAP_AUDIO_FABRIC               (1UL << 27)
#define ZZ9K_SERVICE_AUDIO                  0x0500UL
#define ZZ9K_SERVICE_CRYPTO                 0x0800UL
#define ZZ9K_SERVICE_FLAG_CRYPTO_X25519     (1UL << 16)
#define ZZ9K_SERVICE_FLAG_CRYPTO_MODPOW     (1UL << 22)
#define ZZ9K_SERVICE_FLAG_AUDIO_FABRIC      (1UL << 22)
#define ZZ9K_SERVICE_FLAG_AUDIO_FABRIC_RATE (1UL << 23)
#define ZZ9K_ALLOC_HOST_WINDOW              (1UL << 0)
#define ZZ9K_ENTRY_INLINE_PAYLOAD           (1U << 0)
#define ZZ9K_CRYPTO_KX_X25519               1UL
#define ZZ9K_STATUS_TIMEOUT                 7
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
#define B_DATA  256
#define B_DATAMAX 1520
#define B_BASE  1792
#define B_MOD   2176
#define B_EXP   2560
#define B_EXPMAX 136
#define B_PDST  2704
#define B_SIZE  4096

static struct Library *cbase;          /* the library, for the crypto */
static ZZ9KSharedBuffer sb;
static bc_bool sb_ok;
static struct Task *owner;             /* the task that may use the buffer */
static bc_zz zz;
static char cname[48], cnote[160];

static volatile UBYTE *at(ULONG off) { return (volatile UBYTE *)sb.data + off; }

static void put(ULONG off, const void *p, size_t n)
{
    memcpy((void *)at(off), p, n);
}

static void get(void *p, ULONG off, size_t n)
{
    memcpy(p, (const void *)at(off), n);
}

/* the card reads what the 68k wrote, and the 68k what the card wrote:
 * the cache must not stand in between */
static void to_card(ULONG off, size_t n) { CacheClearE((APTR)at(off), n, CACRF_ClearD); }
static void from_card(ULONG off, size_t n) { CacheClearE((APTR)at(off), n, CACRF_ClearD); }

static void wipe(ULONG off, size_t n)
{
    volatile UBYTE *p = at(off);
    while (n--) *p++ = 0;
}

static bc_bool mine(void) { return FindTask(NULL) == owner; }

static int op_x25519(void *ctx, uint8_t out[32], const uint8_t scalar[32], const uint8_t point[32])
{
    ZZ9KCryptoKxDesc d;
    ZZ9KCryptoResult r;
    LONG st;
    (void)ctx;
    if (!mine()) return BC_ZZS_DECLINE;
    put(B_SC, scalar, 32);
    put(B_PT, point, 32);
    to_card(0, B_DATA);
    memset(&d, 0, sizeof d);
    d.scalar_handle = d.point_handle = d.dst_handle = sb.handle;
    d.scalar_offset = B_SC;
    d.point_offset = B_PT;
    d.dst_offset = B_KDST;
    d.algorithm = ZZ9K_CRYPTO_KX_X25519;
    st = zz_CryptoKeyExchange(cbase, &d, &r);
    if (st == 0) {
        from_card(B_KDST, 32);
        get(out, B_KDST, 32);
    }
    wipe(B_SC, B_DATA - B_SC);
    to_card(B_SC, B_DATA - B_SC);
    return (int)st;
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
    to_card(B_BASE, B_SIZE - B_BASE);
    memset(&d, 0, sizeof d);
    d.base_handle = d.exp_handle = d.mod_handle = d.dst_handle = sb.handle;
    d.base_offset = B_BASE;
    d.exp_offset = B_EXP;
    d.exp_length = e_len;
    d.mod_offset = B_MOD;
    d.mod_length = 384;
    d.dst_offset = B_PDST;
    st = zz_CryptoModPow(cbase, &d, &r);
    if (st == 0) {
        from_card(B_PDST, 384);
        get(out, B_PDST, 384);
    }
    wipe(B_BASE, B_SIZE - B_BASE);
    to_card(B_BASE, B_SIZE - B_BASE);
    return (int)st;
}

/* ChaCha20-Poly1305: ciphertext over the data, the tag right after it */
static int op_seal(void *ctx, const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad,
                   size_t aad_len, uint8_t *data, size_t len, uint8_t tag[16])
{
    ZZ9KCryptoAeadDesc d;
    ZZ9KCryptoResult r;
    LONG st;
    (void)ctx;
    if (!mine() || len > B_DATAMAX - 16 || aad_len > B_AADMAX) return BC_ZZS_DECLINE;
    put(B_NONCE, nonce, 12);
    put(B_KEY, key, 32);
    if (aad_len) put(B_AAD, aad, aad_len);
    put(B_DATA, data, len);
    to_card(0, B_DATA + len);
    memset(&d, 0, sizeof d);
    d.src_handle = d.dst_handle = d.aad_handle = d.key_handle = d.nonce_handle = sb.handle;
    d.src_offset = d.dst_offset = B_DATA;
    d.src_length = len;
    d.aad_offset = B_AAD;
    d.aad_length = aad_len;
    d.key_offset = B_KEY;
    st = zz_CryptoAead(cbase, &d, &r);       /* flags 0: seal, ChaCha20-Poly1305 */
    if (st == 0) {
        from_card(B_DATA, len + 16);
        get(data, B_DATA, len);
        get(tag, B_DATA + len, 16);
    }
    wipe(B_KEY, 32);
    to_card(B_KEY, 32);
    return (int)st;
}

static void crypto_close(void)
{
    if (sb_ok) {
        wipe(0, B_SIZE);
        to_card(0, B_SIZE);
        zz_FreeShared(cbase, sb.handle);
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
    char v[4];

    cname[0] = cnote[0] = 0;
    if (GetVar((STRPTR)"BoingCast/NoZZ9000", (STRPTR)v, sizeof v, GVF_GLOBAL_ONLY) >= 0)
        return BC_FALSE;
    cbase = OpenLibrary((STRPTR)"zz9k.library", 2);
    if (!cbase)
        return BC_FALSE;
    rev = cbase->lib_Revision;
    memset(&caps, 0, sizeof caps);
    memset(&si, 0, sizeof si);
    if (zz_QueryCaps(cbase, &caps) != 0 || caps.magic != ZZ9K_ABI_MAGIC ||
        !(caps.capability_bits & ZZ9K_CAP_CRYPTO) || rev < REV_AEAD ||
        zz_QueryService(cbase, ZZ9K_SERVICE_CRYPTO, &si) != 0) {
        strcpy(cnote, "ZZ9000: no crypto service");
        crypto_close();
        return BC_FALSE;
    }
    memset(&sb, 0, sizeof sb);
    if (zz_AllocShared(cbase, B_SIZE, 64, rev >= REV_ALLOC ? ZZ9K_ALLOC_HOST_WINDOW : 0, &sb) != 0 ||
        !sb.data || sb.length < B_SIZE) {
        strcpy(cnote, "ZZ9000: no shared buffer for the crypto");
        if (sb.handle) zz_FreeShared(cbase, sb.handle);
        crypto_close();
        return BC_FALSE;
    }
    sb_ok = BC_TRUE;
    owner = FindTask(NULL);
    memset(&ops, 0, sizeof ops);
    if (rev >= REV_KX && (si.flags & ZZ9K_SERVICE_FLAG_CRYPTO_X25519)) ops.x25519 = op_x25519;
    if (rev >= REV_MODPOW && (si.flags & ZZ9K_SERVICE_FLAG_CRYPTO_MODPOW)) ops.modpow = op_modpow;
    ops.seal = op_seal;
    if (!bc_zz_attach(&zz, k, &ops, now_us, ctx)) {
        sprintf(cnote, "%.150s", zz.note);
        bc_zz_detach(&zz, k);
        crypto_close();
        return BC_FALSE;
    }
    sprintf(cnote, "%.150s", zz.note);
    sprintf(cname, "ZZ9000 (zz9k.library %u.%u)", (unsigned)cbase->lib_Version, (unsigned)rev);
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
int bc_zz9k_use(void) { return cname[0] ? zz.use : 0; }

/* ---- audio ---- */

static bc_bool fabric_ok(struct Library *b)
{
    ZZ9KCaps caps;
    ZZ9KServiceInfo si;
    memset(&caps, 0, sizeof caps);
    memset(&si, 0, sizeof si);
    return zz_QueryCaps(b, &caps) == 0 && caps.magic == ZZ9K_ABI_MAGIC &&
           (caps.capability_bits & ZZ9K_CAP_AUDIO_FABRIC) &&
           zz_QueryService(b, ZZ9K_SERVICE_AUDIO, &si) == 0 &&
           (si.flags & ZZ9K_SERVICE_FLAG_AUDIO_FABRIC) && (si.flags & ZZ9K_SERVICE_FLAG_AUDIO_FABRIC_RATE);
}

bc_bool bc_zzax_present(void)
{
    struct Library *b = OpenLibrary((STRPTR)"zz9k.library", 2);
    bc_bool ok;
    if (!b) return BC_FALSE;
    ok = fabric_ok(b);
    CloseLibrary(b);
    return ok;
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

static LONG call(struct Library *b, UWORD op, const UBYTE *payload, UBYTE *result)
{
    ZZ9KMailboxEntry req, reply;
    LONG st;
    memset(&req, 0, sizeof req);
    memset(&reply, 0, sizeof reply);
    req.opcode = op;
    req.flags = ZZ9K_ENTRY_INLINE_PAYLOAD;
    req.payload_len = BC_ZZ_PAYLOAD;
    memcpy(req.payload, payload, BC_ZZ_PAYLOAD);
    st = zz_Call(b, &req, &reply, ZZ9K_DEFAULT_TIMEOUT_TICKS);
    if (st == 0 && result) {
        if (reply.opcode != op || reply.payload_len < BC_ZZ_PAYLOAD) return -1;
        memcpy(result, reply.payload, BC_ZZ_PAYLOAD);
    }
    return st;
}

static void sync(void *ctx, volatile void *p, uint32_t n, int dir)
{
    (void)ctx; (void)dir;
    CacheClearE((APTR)p, n, CACRF_ClearD);
}

bc_bool bc_zzax_open(bc_zzax *a, char *err, size_t errcap)
{
    struct ConfigDev *cd;
    UBYTE p[BC_ZZ_PAYLOAD], res[BC_ZZ_PAYLOAD];
    int be, slot;
    bc_bool busy = BC_FALSE;
    LONG st = -1;
    const char *why = "ZZ9000AX not available";

    memset(a, 0, sizeof *a);
    a->base = OpenLibrary((STRPTR)"zz9k.library", 2);
    if (!a->base) { why = "no zz9k.library"; goto fail; }
    if (!fabric_ok(a->base)) { why = "ZZ9000AX firmware too old"; goto fail; }
    cd = find_board();
    if (!cd) { why = "no ZZ9000 board"; goto fail; }
    a->board = (volatile UBYTE *)cd->cd_BoardAddr;
    /* big-endian samples first (no swap); firmware that does not know that
     * flag says BAD_REQUEST, then little-endian with a swap */
    for (be = 1; be >= 0; be--) {
        for (slot = 1; slot <= 2; slot++) {
            bc_zzring_acquire_payload(p, (uint32_t)slot, 44100, (bc_bool)be);
            st = call(a->base, BC_ZZ_OP_RING_ACQUIRE, p, res);
            if (st == 0) {
                if (bc_zzring_grant(&a->g, res, (uint32_t)cd->cd_BoardSize, 44100, (bc_bool)be) != 0) {
                    UBYTE rel[BC_ZZ_PAYLOAD];
                    a->g.slot = (uint32_t)slot;          /* release what we were given */
                    bc_zzring_release_payload(rel, &a->g);
                    call(a->base, BC_ZZ_OP_RING_RELEASE, rel, NULL);
                    why = "ZZ9000AX: unexpected grant";
                    goto fail;
                }
                a->leased = BC_TRUE;
                bc_zzring_init(&a->r, a->board, &a->g, sync, NULL);
                return BC_TRUE;
            }
            if (st == ZZ9K_STATUS_TIMEOUT) { why = "ZZ9000AX does not answer"; goto fail; }
            if (st == BC_ZZS_BUSY) busy = BC_TRUE;
            if (st == BC_ZZS_BAD_REQUEST) break;        /* next byte order (or slot 2 on Zorro II) */
        }
        if (st == ZZ9K_STATUS_UNSUPPORTED) { why = "ZZ9000AX firmware too old"; goto fail; }
    }
    why = busy ? "ZZ9000AX in use" : "ZZ9000AX firmware too old";
fail:
    if (errcap) {
        strncpy(err, why, errcap - 1);
        err[errcap - 1] = 0;
    }
    bc_zzax_close(a);
    return BC_FALSE;
}

void bc_zzax_close(bc_zzax *a)
{
    if (a->leased) {
        UBYTE rel[BC_ZZ_PAYLOAD];
        bc_zzring_release_payload(rel, &a->g);  /* harmless if the lease is gone already */
        call(a->base, BC_ZZ_OP_RING_RELEASE, rel, NULL);
        a->leased = BC_FALSE;
    }
    if (a->base) {
        CloseLibrary(a->base);
        a->base = NULL;
    }
}

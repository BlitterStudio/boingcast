/* bc_mdns.c - mDNS / DNS-SD codec, catalog and classification (see
 * bc_mdns.h). Behaviour follows airplay2-sender-cpp's raop_mdns.cpp.
 *
 * Every packet from the network is treated as hostile until proven
 * otherwise: bounds checks on every byte, a cap on compression jumps, and
 * a dry run over the whole message before a single record is believed.
 * Then the bookkeeping: services, hosts, and a little detective work to
 * decide which announcements belong to the same box. */
#include <string.h>
#include "bc_mdns.h"

/* truncating copy that always terminates */
static void cpy(char *dst, size_t cap, const char *src)
{
    size_t n = 0;
    while (src[n] && n + 1 < cap) { dst[n] = src[n]; n++; }
    dst[n] = 0;
}

/* ASCII lowercase, locale-free (DNS names are compared this way) */
static char lc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

static void lower_copy(char *dst, const char *src, size_t cap)
{
    size_t n = 0;
    while (*src && n + 1 < cap) dst[n++] = lc(*src++);
    dst[n] = 0;
}

/* case-insensitive string equality */
static int ieq(const char *a, const char *b)
{
    while (*a && *b) if (lc(*a++) != lc(*b++)) return 0;
    return *a == *b;
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }

/* ------------------------------------------------------------ query
 * the shout into the void */

/* A 12-byte header with QDCOUNT = n, then each name as length-prefixed
 * labels (dots split them, labels cut at 63, empty ones skipped), type,
 * class IN with the QU bit when a unicast answer is wanted. */
size_t bc_mdns_build_query(uint8_t *out, size_t cap, const bc_mdns_question *q,
                           int n, bc_bool unicast)
{
    size_t len = 12;
    int i;
    if (cap < 12) return 0;
    memset(out, 0, 12);
    out[4] = (uint8_t)(n >> 8);
    out[5] = (uint8_t)n;
    for (i = 0; i < n; i++) {
        const char *s = q[i].name;
        while (*s) {
            const char *dot = strchr(s, '.');
            size_t l = dot ? (size_t)(dot - s) : strlen(s);
            size_t take = l > 63 ? 63 : l;
            if (take) {
                if (len + 1 + take > cap) return 0;
                out[len++] = (uint8_t)take;
                memcpy(out + len, s, take);
                len += take;
            }
            s += l;
            if (*s == '.') s++;
        }
        if (len + 5 > cap) return 0;
        out[len++] = 0;
        out[len++] = (uint8_t)(q[i].type >> 8);
        out[len++] = (uint8_t)q[i].type;
        out[len++] = unicast ? 0x80 : 0;
        out[len++] = 1;
    }
    return len;
}

/* the QR bit in the flags: a response, not somebody else's question */
bc_bool bc_mdns_is_response(const uint8_t *m, size_t len)
{
    return len >= 12 && (m[2] & 0x80) != 0;
}

/* ------------------------------------------------------------ parse
 * and what comes back */

/* Read a (possibly compressed) name at *pos into joined lowercase text and
 * the first label (case kept). Returns 0, or -1 when malformed.
 * Compression pointers are followed at most 32 times, so a pointer loop
 * cannot spin us forever; *pos ends just past the name in the record. */
static int read_name(const uint8_t *d, size_t n, size_t *pos, char *joined,
                     char *first, int *nlabels)
{
    size_t p = *pos, end = 0, jl = 0;
    int jumped = 0, jumps = 0, labels = 0;
    joined[0] = 0;
    if (first) first[0] = 0;
    for (;;) {
        uint8_t len;
        if (p >= n) return -1;
        len = d[p];
        if ((len & 0xC0) == 0xC0) {
            size_t ptr;
            if (p + 1 >= n) return -1;
            ptr = ((size_t)(len & 0x3F) << 8) | d[p + 1];
            if (!jumped) end = p + 2;
            jumped = 1;
            if (++jumps > 32 || ptr >= n) return -1;
            p = ptr;
            continue;
        }
        if (len & 0xC0) return -1;
        p++;
        if (len == 0) {
            if (!jumped) end = p;
            break;
        }
        if (p + len > n) return -1;
        if (++labels > 64) return -1;
        if (jl + (labels > 1) + len + 1 > BC_MDNS_NAME_MAX) return -1;
        if (labels > 1) joined[jl++] = '.';
        {
            size_t i;
            for (i = 0; i < len; i++) joined[jl++] = lc((char)d[p + i]);
            joined[jl] = 0;
            if (labels == 1 && first) {
                size_t fl = len < BC_MDNS_LABEL_MAX - 1 ? len : BC_MDNS_LABEL_MAX - 1;
                memcpy(first, d + p, fl);
                first[fl] = 0;
            }
        }
        p += len;
    }
    *pos = end;
    if (nlabels) *nlabels = labels;
    return 0;
}

/* One walk over the message: skip the questions, then decode every
 * answer, authority and additional record (PTR, SRV, TXT, A; others only
 * skipped). cb may be NULL, which makes it a pure validity check. */
static int parse_pass(const uint8_t *m, size_t len,
                      void (*cb)(void *, const bc_mdns_rr *), void *ctx)
{
    bc_mdns_rr rr;
    char scratch[BC_MDNS_NAME_MAX];
    size_t pos = 12;
    uint16_t qd, i;
    uint32_t count, r;

    if (len < 12) return -1;
    qd = rd16(m + 4);
    count = (uint32_t)rd16(m + 6) + rd16(m + 8) + rd16(m + 10);
    for (i = 0; i < qd; i++) {
        if (read_name(m, len, &pos, scratch, NULL, NULL)) return -1;
        if (pos + 4 > len) return -1;
        pos += 4;
    }
    for (r = 0; r < count; r++) {
        size_t rdlen, rdata, rd_end;
        memset(&rr, 0, sizeof rr);
        if (read_name(m, len, &pos, rr.name, rr.label0, &rr.nlabels)) return -1;
        if (pos + 10 > len) return -1;
        rr.type = rd16(m + pos);
        rr.ttl = bc_get_be32(m + pos + 4);
        rdlen = rd16(m + pos + 8);
        pos += 10;
        if (pos + rdlen > len) return -1;
        rdata = pos;
        rd_end = pos + rdlen;
        switch (rr.type) {
        case BC_MDNS_PTR: {
            size_t p = rdata;
            if (read_name(m, len, &p, rr.target, rr.target0, &rr.ntarget) || p > rd_end) return -1;
            break;
        }
        case BC_MDNS_SRV: {
            size_t p = rdata + 6;
            if (rdlen < 7) return -1;
            rr.port = rd16(m + rdata + 4);
            if (read_name(m, len, &p, rr.target, rr.target0, &rr.ntarget) || p > rd_end) return -1;
            break;
        }
        case BC_MDNS_TXT: {
            size_t p = rdata;
            while (p < rd_end) {
                size_t l = m[p++];
                if (p + l > rd_end) return -1;
                p += l;
            }
            rr.txt = m + rdata;
            rr.txt_len = rdlen;
            break;
        }
        case BC_MDNS_A:
            if (rdlen != 4) return -1;
            rr.ipv4 = bc_get_be32(m + rdata);
            break;
        default:
            break;
        }
        pos = rd_end;
        if (cb) cb(ctx, &rr);
    }
    return 0;
}

int bc_mdns_parse(const uint8_t *m, size_t len,
                  void (*cb)(void *ctx, const bc_mdns_rr *rr), void *ctx)
{
    if (parse_pass(m, len, NULL, NULL)) return -1;      /* all or nothing: a dry run first */
    return parse_pass(m, len, cb, ctx);
}

/* walk the length-prefixed TXT strings, match "key=" (or a bare "key") */
long bc_mdns_txt_get(const uint8_t *txt, size_t len, const char *key, char *out, size_t cap)
{
    size_t p = 0, kl = strlen(key);
    while (p < len) {
        size_t l = txt[p++], i, eq;
        const char *item = (const char *)txt + p;
        if (p + l > len) return -1;
        p += l;
        if (!l) continue;
        for (eq = 0; eq < l && item[eq] != '='; eq++) ;
        if (eq == 0 || eq != kl) continue;
        for (i = 0; i < kl; i++) if (lc(item[i]) != lc(key[i])) break;
        if (i != kl) continue;
        {
            size_t vl = eq < l ? l - eq - 1 : 0, c = vl < cap - 1 ? vl : cap - 1;
            if (cap) {
                memcpy(out, item + eq + 1, eq < l ? c : 0);
                out[eq < l ? c : 0] = 0;
            }
            return (long)vl;
        }
    }
    return -1;
}

/* ------------------------------------------------------------ classify
 * what kind of receiver is this, and how does it want to be greeted? */

/* hex (optional 0x) into a 64-bit (lo, hi) pair; FALSE on junk or empty */
static bc_bool hexval(const char *s, uint32_t *lo, uint32_t *hi)
{
    uint32_t l = 0, h = 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    if (!*s) return BC_FALSE;
    for (; *s; s++) {
        int d;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'f') d = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'F') d = *s - 'A' + 10;
        else return BC_FALSE;
        h = (h << 4) | (l >> 28);
        l = (l << 4) | (uint32_t)d;
    }
    *lo = l;
    *hi = h;
    return BC_TRUE;
}

/* spaces dropped first; "LO,HI" gives two 32-bit halves, one value gives
 * a 64-bit number */
void bc_mdns_parse_features(const char *v, uint32_t *lo, uint32_t *hi)
{
    char s[64], *comma;
    size_t n = 0;
    uint32_t a, b, c, d;
    *lo = *hi = 0;
    for (; *v && n + 1 < sizeof s; v++) if (*v != ' ') s[n++] = *v;
    s[n] = 0;
    comma = strchr(s, ',');
    if (!comma) {
        if (hexval(s, &a, &b)) { *lo = a; *hi = b; }
        return;
    }
    *comma = 0;
    if (!hexval(s, &a, &b)) return;
    *lo = a;
    if (!hexval(comma + 1, &c, &d)) { *hi = b; return; }   /* junk high half: the low value only */
    *hi = c;
}

uint32_t bc_mdns_parse_hex(const char *v)
{
    uint32_t lo, hi;
    return hexval(v, &lo, &hi) ? lo : 0;
}

/* The pairing decision tree: a password (pw or status flag bit 7) wins;
 * AirPlay 2 asks for a PIN when flag bit 9 says so (Macs excepted), else
 * transient pairing; flag bit 3 means legacy pairing; otherwise "et"
 * containing 4 means auth-setup, and none means none. */
void bc_mdns_classify(bc_mdns_receiver *r)
{
    /* features 38, 40, 41, 46, 48, 51 (all in the high word) */
    const uint32_t ft_ap2_hi = (1UL << 6) | (1UL << 8) | (1UL << 9) | (1UL << 14) | (1UL << 16) | (1UL << 19);
    char model[BC_MDNS_LABEL_MAX], et[64];
    bc_bool password, is_mac, wants_pin;
    r->airplay2 = (r->features_hi & ft_ap2_hi) != 0;
    password = r->password || (r->status_flags & (1UL << 7));
    lower_copy(model, r->model, sizeof model);
    is_mac = strncmp(model, "mac", 3) == 0 || strncmp(model, "imac", 4) == 0;
    wants_pin = (r->status_flags & (1UL << 9)) && !is_mac;
    if (password) r->auth = BC_AUTH_PASSWORD;
    else if (r->airplay2) r->auth = wants_pin ? BC_AUTH_PIN : BC_AUTH_TRANSIENT;
    else if (r->status_flags & (1UL << 3)) r->auth = BC_AUTH_LEGACY;
    else {
        bc_bool et4 = BC_FALSE;
        if (bc_mdns_txt_get(r->raop_txt, r->raop_txt_len, "et", et, sizeof et) >= 0) {
            char *p = et;
            while (*p) {
                char *c = strchr(p, ',');
                size_t l = c ? (size_t)(c - p) : strlen(p);
                if (l == 1 && p[0] == '4') et4 = BC_TRUE;
                if (!c) break;
                p = c + 1;
            }
        }
        r->auth = et4 ? BC_AUTH_AUTHSETUP : BC_AUTH_NONE;
    }
}

/* the port to connect to: Cast, else RAOP, else AirPlay */
uint16_t bc_mdns_receiver_port(const bc_mdns_receiver *r)
{
    if (r->auth == BC_AUTH_CAST) return r->cast_port;
    return r->raop_port ? r->raop_port : r->airplay_port;
}

/* ------------------------------------------------------------ catalog
 * the guest list */

void bc_mdns_catalog_init(bc_mdns_catalog *c)
{
    memset(c, 0, sizeof *c);
    c->latin1 = BC_MDNS_LATIN1;
}

static bc_bool ends_with(const char *s, const char *suffix)
{
    size_t a = strlen(s), b = strlen(suffix);
    return a >= b && strcmp(s + a - b, suffix) == 0;
}

/* find the service with this key, or claim a free slot for it; NULL when
 * the table is full */
static bc_mdns_service *svc_get(bc_mdns_service *t, const char *key)
{
    int i, free_i = -1;
    for (i = 0; i < BC_MDNS_SERVICES; i++) {
        if (t[i].used && strcmp(t[i].key, key) == 0) return &t[i];
        if (!t[i].used && free_i < 0) free_i = i;
    }
    if (free_i < 0) return NULL;
    memset(&t[free_i], 0, sizeof t[free_i]);
    t[free_i].used = BC_TRUE;
    cpy(t[free_i].key, BC_MDNS_NAME_MAX, key);
    return &t[free_i];
}

/* a host some receiver's SRV record names */
static bc_bool is_target(const bc_mdns_catalog *c, const char *host)
{
    int i;
    for (i = 0; i < BC_MDNS_SERVICES; i++)
        if ((c->raop[i].used && c->raop[i].have_srv && !strcmp(c->raop[i].target, host)) ||
            (c->airplay[i].used && c->airplay[i].have_srv && !strcmp(c->airplay[i].target, host)) ||
            (c->cast[i].used && c->cast[i].have_srv && !strcmp(c->cast[i].target, host)))
            return BC_TRUE;
    return BC_FALSE;
}

/* which table an instance name belongs to, by its service suffix */
static bc_mdns_service *svc_for(bc_mdns_catalog *c, const char *name)
{
    if (ends_with(name, "." BC_MDNS_RAOP)) return c->raop;
    if (ends_with(name, "." BC_MDNS_AIRPLAY)) return c->airplay;
    if (ends_with(name, "." BC_MDNS_CAST)) return c->cast;
    return NULL;
}

/* Fold one record into the catalog: PTR creates (or, with TTL 0, drops)
 * an instance, SRV gives it host and port, TXT its key/value list (one
 * that does not fit is stored empty), A maps a host to an address. */
void bc_mdns_catalog_add(bc_mdns_catalog *c, const bc_mdns_rr *rr)
{
    bc_mdns_service *t, *s;
    int i;
    switch (rr->type) {
    case BC_MDNS_PTR:
        t = strcmp(rr->name, BC_MDNS_RAOP) == 0 ? c->raop :
            strcmp(rr->name, BC_MDNS_AIRPLAY) == 0 ? c->airplay :
            strcmp(rr->name, BC_MDNS_CAST) == 0 ? c->cast : NULL;
        if (!t || rr->ntarget == 0) break;
        if (rr->ttl == 0) {             /* a goodbye: the receiver is leaving */
            for (i = 0; i < BC_MDNS_SERVICES; i++)
                if (t[i].used && strcmp(t[i].key, rr->target) == 0) t[i].used = BC_FALSE;
            break;
        }
        s = svc_get(t, rr->target);
        if (s && !s->display[0]) cpy(s->display, BC_MDNS_LABEL_MAX, rr->target0);
        break;
    case BC_MDNS_SRV:
        t = svc_for(c, rr->name);
        if (!t || rr->nlabels == 0 || rr->port == 0) break;
        s = svc_get(t, rr->name);
        if (!s) break;
        cpy(s->display, BC_MDNS_LABEL_MAX, rr->label0);
        cpy(s->target, BC_MDNS_NAME_MAX, rr->target);
        s->port = rr->port;
        s->have_srv = BC_TRUE;
        break;
    case BC_MDNS_TXT:
        t = svc_for(c, rr->name);
        if (!t || rr->nlabels == 0) break;
        s = svc_get(t, rr->name);
        if (!s) break;
        if (!s->display[0]) cpy(s->display, BC_MDNS_LABEL_MAX, rr->label0);
        s->txt_len = rr->txt_len < BC_MDNS_TXT_MAX ? rr->txt_len : 0;
        memcpy(s->txt, rr->txt, s->txt_len);
        break;
    case BC_MDNS_A:
        for (i = 0; i < c->nhosts; i++)
            if (strcmp(c->hosts[i].name, rr->name) == 0) break;
        if (i == c->nhosts) {
            if (c->nhosts == BC_MDNS_HOSTS) {
                /* full (a busy network: printers, phones, ...): give up the
                 * slot of a host no receiver points at */
                for (i = 0; i < c->nhosts; i++)
                    if (!is_target(c, c->hosts[i].name)) break;
                if (i == c->nhosts) break;
            } else {
                c->nhosts++;
            }
            cpy(c->hosts[i].name, BC_MDNS_NAME_MAX, rr->name);
        }
        c->hosts[i].ip = rr->ipv4;
        break;
    default:
        break;
    }
}

static void add_cb(void *ctx, const bc_mdns_rr *rr) { bc_mdns_catalog_add((bc_mdns_catalog *)ctx, rr); }

/* parse and fold in a whole message (nothing at all if it is malformed) */
int bc_mdns_catalog_add_message(bc_mdns_catalog *c, const uint8_t *m, size_t len)
{
    return bc_mdns_parse(m, len, add_cb, c);
}

/* the address for a host name, if an A record told us; 1 when found */
static int host_ip(const bc_mdns_catalog *c, const char *host, uint32_t *ip)
{
    int i;
    for (i = 0; i < c->nhosts; i++)
        if (strcmp(c->hosts[i].name, host) == 0) { *ip = c->hosts[i].ip; return 1; }
    return 0;
}

/* indices of used services, sorted by key (std::map order); an insertion
 * sort, fine for 24 entries */
static int sorted(const bc_mdns_service *t, int *idx)
{
    int n = 0, i, j;
    for (i = 0; i < BC_MDNS_SERVICES; i++)
        if (t[i].used) idx[n++] = i;
    for (i = 1; i < n; i++)
        for (j = i; j > 0 && strcmp(t[idx[j - 1]].key, t[idx[j]].key) > 0; j--) {
            int x = idx[j]; idx[j] = idx[j - 1]; idx[j - 1] = x;
        }
    return n;
}

/* A RAOP name prefix of twelve hex digits becomes the MAC-style device id
 * "AA:BB:CC:DD:EE:FF" (uppercase); anything else is copied as is. */
static void colonize(char *out, const char *s, size_t l)
{
    static const char hx[] = "0123456789ABCDEF";
    size_t i;
    if (l == 12) {
        for (i = 0; i < 12; i++) {
            char ch = s[i];
            if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F'))) break;
        }
        if (i == 12) {
            size_t n = 0;
            for (i = 0; i < 12; i += 2) {
                if (i) out[n++] = ':';
                out[n++] = (char)(s[i] >= 'a' ? s[i] - 32 : s[i]);
                out[n++] = (char)(s[i + 1] >= 'a' ? s[i + 1] - 32 : s[i + 1]);
            }
            out[n] = 0;
            (void)hx;
            return;
        }
    }
    if (l >= BC_MDNS_LABEL_MAX) l = BC_MDNS_LABEL_MAX - 1;
    memcpy(out, s, l);
    out[l] = 0;
}

/* a TXT flag: "true", "1" or "yes", any case */
static bc_bool txt_true(const uint8_t *t, size_t n, const char *key)
{
    char v[16], low[16];
    if (bc_mdns_txt_get(t, n, key, v, sizeof v) < 0) return BC_FALSE;
    lower_copy(low, v, sizeof low);
    return !strcmp(low, "true") || !strcmp(low, "1") || !strcmp(low, "yes");
}

/* Fill in model, features, status flags, password and device id from the
 * TXT records (RAOP keys first, the _airplay names as fallback), then
 * classify. */
static void finish(bc_mdns_receiver *r)
{
    char v[96];
    if (bc_mdns_txt_get(r->raop_txt, r->raop_txt_len, "am", v, sizeof v) > 0 ||
        bc_mdns_txt_get(r->airplay_txt, r->airplay_txt_len, "model", v, sizeof v) >= 0)
        cpy(r->model, BC_MDNS_LABEL_MAX, v);
    if (!(bc_mdns_txt_get(r->raop_txt, r->raop_txt_len, "ft", v, sizeof v) > 0) &&
        bc_mdns_txt_get(r->airplay_txt, r->airplay_txt_len, "features", v, sizeof v) < 0)
        v[0] = 0;
    bc_mdns_parse_features(v, &r->features_lo, &r->features_hi);
    if (!(bc_mdns_txt_get(r->raop_txt, r->raop_txt_len, "sf", v, sizeof v) > 0) &&
        bc_mdns_txt_get(r->airplay_txt, r->airplay_txt_len, "flags", v, sizeof v) < 0)
        v[0] = 0;
    r->status_flags = bc_mdns_parse_hex(v);
    r->password = txt_true(r->raop_txt, r->raop_txt_len, "pw") ||
                  txt_true(r->airplay_txt, r->airplay_txt_len, "pw");
    if (bc_mdns_txt_get(r->airplay_txt, r->airplay_txt_len, "deviceid", v, sizeof v) > 0)
        cpy(r->device_id, BC_MDNS_LABEL_MAX, v);
    bc_mdns_classify(r);
}

/* Two device ids, "AA:BB:CC:DD:EE:FF" or "AABBCCDDEEFF", any case: 1 the
 * same device, 0 two different ones, -1 when one of them is unknown. Names
 * are free text and clash (a HomeKit hub calling itself after the room the
 * Apple TV lives in); the MAC-ish id does not. */
static int id_cmp(const char *a, const char *b)
{
    if (!a[0] || !b[0]) return -1;
    for (;;) {
        while (*a == ':') a++;
        while (*b == ':') b++;
        if (!*a || !*b) return !*a && !*b;
        if (lc(*a++) != lc(*b++)) return 0;
    }
}

/* Who keeps the plain name when two boxes share it: a full AirPlay device
 * (RAOP and _airplay) beats half of one, Apple's own hardware beats a
 * third-party bridge. */
static int twin_rank(const bc_mdns_receiver *r)
{
    static const char *const apple[] = { "AppleTV", "AudioAccessory", "AirPort", "Mac", "iMac", NULL };
    int k, rank = (r->raop_port && r->airplay_port) ? 2 : 0;
    for (k = 0; apple[k]; k++)
        if (!strncmp(r->model, apple[k], strlen(apple[k]))) { rank++; break; }
    return rank;
}

/* UTF-8 to ISO-8859-1 in place (the result is never longer). Code points
 * up to U+00FF become their byte, typographic quotes and dashes their ASCII
 * look-alikes, anything else beyond Latin-1 a '?'. Bytes that do not start
 * a valid sequence are kept as they are (so Latin-1 text passes through
 * unchanged), except C1 controls (0x80..0x9F), which become '?', and a
 * sequence cut short by the end of the string, which becomes one '?'. */
void bc_mdns_utf8_to_latin1(char *str)
{
    unsigned char *s = (unsigned char *)str, *d = (unsigned char *)str;
    while (*s) {
        unsigned long cp;
        unsigned b = *s, need, k;
        if (b < 0x80) { *d++ = *s++; continue; }
        need = (b >= 0xC2 && b <= 0xDF) ? 1 : (b >= 0xE0 && b <= 0xEF) ? 2 :
               (b >= 0xF0 && b <= 0xF4) ? 3 : 0;
        cp = need == 1 ? (b & 0x1Fu) : need == 2 ? (b & 0x0Fu) : (b & 0x07u);
        for (k = 1; k <= need; k++) {
            if ((s[k] & 0xC0) != 0x80) break;
            cp = (cp << 6) | (s[k] & 0x3Fu);
        }
        if (need && k > need) {                 /* a complete sequence */
            /* overlong forms and surrogates are not text */
            if ((need == 2 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) ||
                (need == 3 && (cp < 0x10000 || cp > 0x10FFFF))) cp = '?';
            else if (cp == 0x2018 || cp == 0x2019 || cp == 0x201A || cp == 0x2032) cp = '\'';
            else if (cp == 0x201C || cp == 0x201D || cp == 0x201E || cp == 0x2033) cp = '"';
            else if (cp >= 0x2010 && cp <= 0x2015) cp = '-';
            else if (cp == 0x2009 || cp == 0x202F) cp = ' ';
            else if (cp > 0xFF || cp < 0xA0) cp = '?';    /* C1 controls too */
            *d++ = (unsigned char)cp;
            s += need + 1;
        } else if (need && k > 1 && !s[k]) {    /* cut off by the end */
            *d++ = '?';
            s += k;
        } else {                                /* not UTF-8: keep the byte */
            *d++ = (unsigned char)(b < 0xA0 ? '?' : b);
            s++;
        }
    }
    *d = 0;
}

/* name and model as the Amiga shows them (when the catalog asks for it) */
static void localize(const bc_mdns_catalog *c, bc_mdns_receiver *r)
{
    if (!c->latin1) return;
    bc_mdns_utf8_to_latin1(r->name);
    bc_mdns_utf8_to_latin1(r->model);
}

static bc_bool is_cast(const bc_mdns_receiver *r) { return r->auth == BC_AUTH_CAST; }

/* Two entries of one name: the same box? The ids decide when both are
 * known; else the same host name says yes, two different addresses say no.
 * With nothing to tell them apart (a stale record, an address not yet
 * resolved) they count as one, as before. */
static bc_bool same_box(const bc_mdns_receiver *a, const bc_mdns_receiver *b)
{
    int id = id_cmp(a->device_id, b->device_id);
    if (id >= 0) return id ? BC_TRUE : BC_FALSE;
    if (a->host[0] && ieq(a->host, b->host)) return BC_TRUE;
    if (a->ip && b->ip) return a->ip == b->ip ? BC_TRUE : BC_FALSE;
    return BC_TRUE;
}

/* Fold a finished entry into the list: onto an entry for the same box
 * (same name, same kind, same_box; the one with an address and the _airplay
 * record wins), else into a free slot. 1 when it found a place. */
static int fold_in(bc_mdns_receiver *out, int *n, int max, const bc_mdns_receiver *r)
{
    int k;
    for (k = 0; k < *n; k++)
        if (is_cast(&out[k]) == is_cast(r) && ieq(out[k].name, r->name) && same_box(&out[k], r)) {
            if ((r->ip && !out[k].ip) || (r->airplay_txt_len && !out[k].airplay_txt_len))
                out[k] = *r;
            return 1;
        }
    if (*n >= max) return 0;
    out[(*n)++] = *r;
    return 1;
}

/* stable sort by name, case-insensitive (insertion sort, small n) */
static void sort_by_name(bc_mdns_receiver *out, int n)
{
    static bc_mdns_receiver tmp;
    int i, j;
    for (i = 1; i < n; i++) {
        for (j = i; j > 0; j--) {
            char x[BC_MDNS_LABEL_MAX], y[BC_MDNS_LABEL_MAX];
            lower_copy(x, out[j - 1].name, sizeof x);
            lower_copy(y, out[j].name, sizeof y);
            if (strcmp(x, y) <= 0) break;
            tmp = out[j]; out[j] = out[j - 1]; out[j - 1] = tmp;
        }
    }
}

/* Different boxes sharing a name (the same box was folded together
 * already): the one that looks like a full AirPlay device made by Apple
 * keeps the plain name (twin_rank), each other one gets its model, or a
 * number, tacked on, so that a name picks exactly one box again. The list
 * is sorted by name, so the twins sit next to each other. */
static void name_twins(bc_mdns_receiver *out, int n)
{
    static bc_mdns_receiver tmp;
    int a = 0, b, i, j, best;
    while (a < n) {
        for (b = a + 1; b < n && ieq(out[a].name, out[b].name); b++) ;
        best = a;
        for (i = a + 1; i < b; i++)
            if (twin_rank(&out[i]) > twin_rank(&out[best])) best = i;
        if (best != a) {                /* to the front; the others keep their order */
            tmp = out[best];
            for (i = best; i > a; i--) out[i] = out[i - 1];
            out[a] = tmp;
        }
        for (i = a + 1; i < b; i++) {
            char tag[BC_MDNS_LABEL_MAX];
            size_t l, tl;
            int k = 2;
            for (;;) {
                if (k == 2 && out[i].model[0] && strcmp(out[i].model, out[a].model)) {
                    cpy(tag + 2, sizeof tag - 4, out[i].model);
                } else {
                    tag[2] = (char)('0' + (k < 10 ? k : 9));
                    tag[3] = 0;
                }
                tag[0] = ' '; tag[1] = '(';
                tl = strlen(tag);
                tag[tl] = ')'; tag[tl + 1] = 0; tl++;
                l = strlen(out[a].name);
                if (l + tl >= BC_MDNS_LABEL_MAX) l = BC_MDNS_LABEL_MAX - 1 - tl;
                memcpy(out[i].name, out[a].name, l);
                strcpy(out[i].name + l, tag);
                /* a third twin, or a real device already called that */
                for (j = 0; j < n; j++)
                    if (j != i && ieq(out[j].name, out[i].name)) break;
                if (j == n || k >= 9) break;
                k++;
            }
        }
        a = b;
    }
}

/* The big merge. Each RAOP service becomes a receiver, paired with the
 * _airplay service on the same host (the one with the same name if there
 * are several), or failing that the same name on any host. Leftover
 * _airplay services stand alone, Cast devices join after. Each entry is
 * folded into the list as it is made (one box seen twice becomes one
 * entry), so max limits distinct receivers, not raw records. With more
 * than max, Cast keeps at least half the slots (or as many as it has), the
 * AirPlay side the rest, losing entries from the end of its key order.
 * Then sort by name and give twins distinct names. */
int bc_mdns_receivers(const bc_mdns_catalog *c, bc_mdns_receiver *out, int max)
{
    static bc_mdns_receiver cand;       /* the entry under construction */
    int ri[BC_MDNS_SERVICES], ai[BC_MDNS_SERVICES], nr, na, i, j, n = 0, nap;
    bc_bool used_ap[BC_MDNS_SERVICES];
    if (max <= 0) return 0;
    memset(used_ap, 0, sizeof used_ap);
    nr = sorted(c->raop, ri);
    na = sorted(c->airplay, ai);
    for (i = 0; i < nr; i++) {
        const bc_mdns_service *s = &c->raop[ri[i]];
        bc_mdns_receiver *r = &cand;
        const char *at;
        const bc_mdns_service *match = NULL;
        int mi = -1;
        if (!s->have_srv) continue;
        memset(r, 0, sizeof *r);
        at = strchr(s->display, '@');
        if (at) {
            colonize(r->device_id, s->display, (size_t)(at - s->display));
            cpy(r->name, BC_MDNS_LABEL_MAX, at + 1);
        } else {
            cpy(r->name, BC_MDNS_LABEL_MAX, s->display);
        }
        cpy(r->host, BC_MDNS_NAME_MAX, s->target);
        r->raop_port = s->port;
        memcpy(r->raop_txt, s->txt, s->txt_len);
        r->raop_txt_len = s->txt_len;
        host_ip(c, s->target, &r->ip);
        for (j = 0; j < na; j++) {
            const bc_mdns_service *a = &c->airplay[ai[j]];
            bc_bool same;
            if (!a->have_srv || used_ap[ai[j]] || strcmp(a->target, s->target)) continue;
            same = ieq(a->display, r->name);
            if (!match || same) { match = a; mi = ai[j]; }
            if (same) break;
        }
        /* host renamed (a sleeping Apple TV, a name conflict): the same
         * name on another host is still the same receiver */
        for (j = 0; !match && j < na; j++) {
            const bc_mdns_service *a = &c->airplay[ai[j]];
            char id[BC_MDNS_LABEL_MAX];
            uint32_t aip = 0;
            int same;
            if (!a->have_srv || used_ap[ai[j]] || !ieq(a->display, r->name)) continue;
            /* ...unless its id, or without one its address, says it is
             * somebody else wearing the name */
            same = bc_mdns_txt_get(a->txt, a->txt_len, "deviceid", id, sizeof id) > 0 ?
                   id_cmp(id, r->device_id) : -1;
            if (same == 0) continue;
            if (same < 0 && r->ip && host_ip(c, a->target, &aip) && aip != r->ip) continue;
            match = a; mi = ai[j];
        }
        if (match) {
            used_ap[mi] = BC_TRUE;
            r->airplay_port = match->port;
            memcpy(r->airplay_txt, match->txt, match->txt_len);
            r->airplay_txt_len = match->txt_len;
            if (match->display[0]) cpy(r->name, BC_MDNS_LABEL_MAX, match->display);
        }
        finish(r);
        localize(c, r);
        fold_in(out, &n, max, r);
    }
    for (j = 0; j < na; j++) {
        const bc_mdns_service *a = &c->airplay[ai[j]];
        bc_mdns_receiver *r = &cand;
        if (!a->have_srv || used_ap[ai[j]]) continue;
        memset(r, 0, sizeof *r);
        cpy(r->name, BC_MDNS_LABEL_MAX, a->display);
        cpy(r->host, BC_MDNS_NAME_MAX, a->target);
        r->airplay_port = a->port;
        memcpy(r->airplay_txt, a->txt, a->txt_len);
        r->airplay_txt_len = a->txt_len;
        host_ip(c, a->target, &r->ip);
        finish(r);
        localize(c, r);
        fold_in(out, &n, max, r);
    }
    nap = n;                            /* out[0..nap) AirPlay, out[nap..n) Cast */
    /* Google Cast receivers: the friendly name is in the TXT record (fn=) */
    {
        int ci[BC_MDNS_SERVICES], nc = sorted(c->cast, ci);
        for (j = 0; j < nc; j++) {
            const bc_mdns_service *a = &c->cast[ci[j]];
            bc_mdns_receiver *r = &cand;
            char v[BC_MDNS_LABEL_MAX];
            if (!a->have_srv) continue;
            if (bc_mdns_txt_get(a->txt, a->txt_len, "md", v, sizeof v) >= 0 &&
                strstr(v, "Group")) continue;           /* a speaker group: not one receiver */
            memset(r, 0, sizeof *r);
            if (bc_mdns_txt_get(a->txt, a->txt_len, "fn", v, sizeof v) > 0) cpy(r->name, BC_MDNS_LABEL_MAX, v);
            else cpy(r->name, BC_MDNS_LABEL_MAX, a->display);
            if (bc_mdns_txt_get(a->txt, a->txt_len, "md", v, sizeof v) > 0) cpy(r->model, BC_MDNS_LABEL_MAX, v);
            if (bc_mdns_txt_get(a->txt, a->txt_len, "id", v, sizeof v) > 0) cpy(r->device_id, BC_MDNS_LABEL_MAX, v);
            cpy(r->host, BC_MDNS_NAME_MAX, a->target);
            r->cast_port = a->port;
            r->auth = BC_AUTH_CAST;
            host_ip(c, a->target, &r->ip);
            localize(c, r);
            if (fold_in(out, &n, max, r)) continue;
            /* full: Cast is owed half the list, so it takes the last
             * AirPlay slot while it has less */
            if (n - nap >= max / 2 || nap == 0) continue;
            memmove(&out[nap - 1], &out[nap], (size_t)(n - nap) * sizeof *out);
            nap--;
            out[n - 1] = *r;
        }
    }
    /* the same name as an AirPlay receiver (an Android TV next to an Apple
     * TV, both "Living Room"): tell them apart */
    for (i = nap; i < n; i++)
        for (j = 0; j < nap; j++)
            if (ieq(out[j].name, out[i].name)) {
                size_t l = strlen(out[i].name);
                if (l > BC_MDNS_LABEL_MAX - 8) l = BC_MDNS_LABEL_MAX - 8;
                strcpy(out[i].name + l, " (Cast)");
                break;
            }
    sort_by_name(out, n);
    name_twins(out, n);
    sort_by_name(out, n);
    return n;
}

/* SRV targets of all three tables that still lack an A record, without
 * duplicates */
int bc_mdns_unresolved(const bc_mdns_catalog *c, const char **out, int max)
{
    const bc_mdns_service *tabs[3];
    int n = 0, t, i, k;
    tabs[0] = c->raop;
    tabs[1] = c->airplay;
    tabs[2] = c->cast;
    for (t = 0; t < 3; t++)
        for (i = 0; i < BC_MDNS_SERVICES; i++) {
            const bc_mdns_service *s = &tabs[t][i];
            uint32_t ip;
            int dup = 0;
            if (!s->used || !s->have_srv || !s->target[0] || host_ip(c, s->target, &ip)) continue;
            for (k = 0; k < n; k++) if (!strcmp(out[k], s->target)) dup = 1;
            if (!dup && n < max) out[n++] = s->target;
        }
    /* sorted, as a std::set */
    for (i = 1; i < n; i++)
        for (k = i; k > 0 && strcmp(out[k - 1], out[k]) > 0; k--) {
            const char *x = out[k]; out[k] = out[k - 1]; out[k - 1] = x;
        }
    return n;
}

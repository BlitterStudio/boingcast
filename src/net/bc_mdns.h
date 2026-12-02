/* bc_mdns.h - DNS-SD over multicast DNS: query builder, message parser, a
 * catalog that merges _raop._tcp and _airplay._tcp announcements into
 * receivers, and the pairing classification from their TXT flags.
 * C99 port of airplay2-sender-cpp's raop_mdns (codec, catalog, classify);
 * the socket side lives in the host. Fixed-size tables, no allocation.
 *
 * Shout into the multicast void, collect who answers, and stitch the
 * scattered PTR, SRV, TXT and A records back into receivers you can
 * actually click on. No allocation means nothing to fragment. */
#ifndef BC_MDNS_H
#define BC_MDNS_H

#include "../core/bc_types.h"
#include "../core/bc_sender.h"

#define BC_MDNS_A    1
#define BC_MDNS_PTR  12
#define BC_MDNS_TXT  16
#define BC_MDNS_SRV  33

#define BC_MDNS_RAOP    "_raop._tcp.local"
#define BC_MDNS_AIRPLAY "_airplay._tcp.local"
#define BC_MDNS_CAST    "_googlecast._tcp.local"

#define BC_MDNS_NAME_MAX  256
#define BC_MDNS_LABEL_MAX 64
#define BC_MDNS_TXT_MAX   512
#define BC_MDNS_SERVICES  24
#define BC_MDNS_HOSTS     32

/* Receiver names and models arrive in UTF-8; the Amiga shows ISO-8859-1.
 * The catalog converts them when its latin1 flag is set (the default on
 * the Amiga), so every user of bc_mdns_receivers sees one spelling. */
#ifndef BC_MDNS_LATIN1
#ifdef BC_AMIGA
#define BC_MDNS_LATIN1 BC_TRUE
#else
#define BC_MDNS_LATIN1 BC_FALSE
#endif
#endif

typedef struct bc_mdns_question {
    const char *name;
    uint16_t type;
} bc_mdns_question;

/* Returns the length, or 0 if it does not fit. */
size_t bc_mdns_build_query(uint8_t *out, size_t cap, const bc_mdns_question *q,
                           int n, bc_bool unicast_response);
bc_bool bc_mdns_is_response(const uint8_t *m, size_t len);

typedef struct bc_mdns_rr {
    char name[BC_MDNS_NAME_MAX];            /* owner, joined, lowercase */
    char label0[BC_MDNS_LABEL_MAX];         /* owner's first label, case kept */
    int nlabels;
    uint16_t type;
    uint32_t ttl;
    char target[BC_MDNS_NAME_MAX];          /* PTR/SRV target, lowercase */
    char target0[BC_MDNS_LABEL_MAX];        /* its first label, case kept */
    int ntarget;
    uint16_t port;                          /* SRV */
    uint32_t ipv4;                          /* A, host order */
    const uint8_t *txt;                     /* TXT rdata, raw */
    size_t txt_len;
} bc_mdns_rr;

/* Calls cb for every answer, authority and additional record, but only if
 * the whole message is well formed. Returns 0, or -1 for a malformed one
 * (then cb was not called). */
int bc_mdns_parse(const uint8_t *m, size_t len,
                  void (*cb)(void *ctx, const bc_mdns_rr *rr), void *ctx);

/* TXT lookup: key case-insensitive, first occurrence wins, "key" alone
 * gives "". Returns the value length, or -1 when absent. */
long bc_mdns_txt_get(const uint8_t *txt, size_t len, const char *key,
                     char *out, size_t cap);

/* one receiver as the UI sees it: everything the catalog knew, merged */
typedef struct bc_mdns_receiver {
    char name[BC_MDNS_LABEL_MAX];           /* friendly name */
    char device_id[BC_MDNS_LABEL_MAX];
    char host[BC_MDNS_NAME_MAX];            /* "living-room.local" */
    uint32_t ip;                            /* 0 when no A record arrived */
    uint16_t raop_port, airplay_port;
    uint16_t cast_port;                     /* a Google Cast receiver (auth BC_AUTH_CAST) */
    char model[BC_MDNS_LABEL_MAX];
    uint32_t features_lo, features_hi;
    uint32_t status_flags;
    bc_bool password, airplay2;
    bc_auth auth;
    uint8_t raop_txt[BC_MDNS_TXT_MAX], airplay_txt[BC_MDNS_TXT_MAX];
    size_t raop_txt_len, airplay_txt_len;
} bc_mdns_receiver;

uint16_t bc_mdns_receiver_port(const bc_mdns_receiver *r);
/* features from "0xLO,0xHI" or "0xVALUE" */
void bc_mdns_parse_features(const char *v, uint32_t *lo, uint32_t *hi);
uint32_t bc_mdns_parse_hex(const char *v);
/* Sets airplay2 and auth from features, flags, password and model. */
void bc_mdns_classify(bc_mdns_receiver *r);

/* one service instance as announced (PTR + SRV + TXT) */
typedef struct bc_mdns_service {
    bc_bool used, have_srv;
    char key[BC_MDNS_NAME_MAX];             /* lowercase instance name */
    char display[BC_MDNS_LABEL_MAX];
    char target[BC_MDNS_NAME_MAX];
    uint16_t port;
    uint8_t txt[BC_MDNS_TXT_MAX];
    size_t txt_len;
} bc_mdns_service;

/* everything heard so far: three service tables and the A records */
typedef struct bc_mdns_catalog {
    bc_mdns_service raop[BC_MDNS_SERVICES], airplay[BC_MDNS_SERVICES], cast[BC_MDNS_SERVICES];
    struct { char name[BC_MDNS_NAME_MAX]; uint32_t ip; } hosts[BC_MDNS_HOSTS];
    int nhosts;
    bc_bool latin1;                         /* names to ISO-8859-1 (BC_MDNS_LATIN1) */
} bc_mdns_catalog;

void bc_mdns_catalog_init(bc_mdns_catalog *c);
void bc_mdns_catalog_add(bc_mdns_catalog *c, const bc_mdns_rr *rr);
/* Parse one message into the catalog. */
int bc_mdns_catalog_add_message(bc_mdns_catalog *c, const uint8_t *m, size_t len);
/* Receivers, sorted by name (case-insensitive), one entry per box, names
 * made unique. max limits the merged list; Cast keeps at least half of it
 * when there are more. Returns the count. */
int bc_mdns_receivers(const bc_mdns_catalog *c, bc_mdns_receiver *out, int max);
/* SRV targets still without an address (to query for their A record). */
int bc_mdns_unresolved(const bc_mdns_catalog *c, const char **out, int max);

/* UTF-8 to ISO-8859-1 in place: beyond Latin-1 becomes '?' (typographic
 * quotes and dashes their ASCII look-alikes); bytes that are not UTF-8 stay
 * as they are, so Latin-1 text passes unchanged. */
void bc_mdns_utf8_to_latin1(char *s);

#endif

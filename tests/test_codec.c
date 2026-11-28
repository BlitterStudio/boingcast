/* test_codec.c - the wire formats of the Apple world: TLV8 (fragmented at
 * 255 bytes) and binary plists, built and parsed. */
#include "bc_test.h"
#include "../src/core/bc_tlv8.h"
#include "../src/core/bc_bplist.h"
#include "vectors_plist.h"

/* writing, fragmenting, reading back, and the error paths: missing, too
 * long, truncated, overflow */
static void test_tlv(void)
{
    static uint8_t big[600], buf[1024], out[700];
    bc_tlvw w;
    long n;
    int i;

    for (i = 0; i < 600; i++) big[i] = (uint8_t)i;
    bc_tlv_init(&w, buf, sizeof buf);
    bc_tlv_put_byte(&w, BC_TLV_STATE, 1);
    bc_tlv_put(&w, BC_TLV_PUBLICKEY, big, 600);       /* 255 + 255 + 90 */
    bc_tlv_put(&w, BC_TLV_METHOD, NULL, 0);
    BC_CHECK(!w.overflow && w.len == 3 + 606 + 2);
    BC_CHECK(buf[3] == BC_TLV_PUBLICKEY && buf[4] == 255 && buf[260] == BC_TLV_PUBLICKEY);
    n = bc_tlv_get(buf, w.len, BC_TLV_PUBLICKEY, out, sizeof out);
    BC_CHECK(n == 600 && memcmp(out, big, 600) == 0);
    BC_CHECK(bc_tlv_get(buf, w.len, BC_TLV_STATE, out, 1) == 1 && out[0] == 1);
    BC_CHECK(bc_tlv_get(buf, w.len, BC_TLV_METHOD, out, 1) == 0);
    BC_CHECK(bc_tlv_get(buf, w.len, BC_TLV_ERROR, out, 1) == -1);
    BC_CHECK(bc_tlv_get(buf, w.len, BC_TLV_PUBLICKEY, out, 100) == -1);   /* too long */
    BC_CHECK(bc_tlv_get(buf, 4, BC_TLV_PUBLICKEY, out, sizeof out) == -1); /* truncated */
    bc_tlv_init(&w, buf, 10);
    bc_tlv_put(&w, BC_TLV_SALT, big, 16);
    BC_CHECK(w.overflow);
}

/* a SETUP stream dict, built node by node; must match the vector byte for byte */
static void test_plist_build(void)
{
    static bc_pl_node nodes[40];
    static uint8_t out[1024], shk[32];
    bc_plb b;
    int root, arr, st, i;
    size_t n;

    for (i = 0; i < 32; i++) shk[i] = (uint8_t)i;
    bc_plb_init(&b, nodes, 40);
    root = bc_plb_dict(&b, -1, NULL);
    arr = bc_plb_array(&b, root, "streams");
    st = bc_plb_dict(&b, arr, NULL);
    bc_plb_int(&b, st, "audioFormat", 0x40000);
    bc_plb_str(&b, st, "audioMode", "default");
    bc_plb_int(&b, st, "controlPort", 50012);
    bc_plb_int(&b, st, "ct", 2);
    bc_plb_bool(&b, st, "isMedia", BC_TRUE);
    bc_plb_int(&b, st, "latencyMax", 88200);
    bc_plb_int(&b, st, "latencyMin", 11025);
    bc_plb_data(&b, st, "shk", shk, 32);
    bc_plb_int(&b, st, "spf", 352);
    bc_plb_int(&b, st, "sr", 44100);
    bc_plb_int(&b, st, "type", 0x60);
    bc_plb_bool(&b, st, "supportsDynamicStreamID", BC_FALSE);
    bc_plb_int(&b, st, "streamConnectionID", 1234567890123LL);
    n = bc_plb_encode(&b, out, sizeof out);
    BC_CHECK(n == sizeof pl_setup);
    BC_CHECK_MEM(out, pl_setup, sizeof pl_setup);
    BC_CHECK(bc_plb_encode(&b, out, 20) == 0);
}

/* the reader on a receiver-style response, a cut trailer and our own SETUP */
static void test_plist_read(void)
{
    bc_plr r;
    int64_t v;
    long s0, arr, name;
    const uint8_t *p;
    size_t len;

    BC_CHECK(bc_plr_init(&r, pl_resp, sizeof pl_resp) == 0);
    BC_CHECK(bc_plr_type(&r, 0) == BC_PL_DICT);
    BC_CHECK(bc_plr_get_int(&r, 0, "eventPort", &v) == 0 && v == 51234);
    arr = bc_plr_dict_get(&r, 0, "streams");
    BC_CHECK(bc_plr_array_count(&r, (uint32_t)arr) == 1);
    s0 = bc_plr_array_get(&r, (uint32_t)arr, 0);
    BC_CHECK(bc_plr_get_int(&r, (uint32_t)s0, "dataPort", &v) == 0 && v == 6001);
    BC_CHECK(bc_plr_get_int(&r, (uint32_t)s0, "controlPort", &v) == 0 && v == 6002);
    name = bc_plr_dict_get(&r, 0, "name");
    BC_CHECK(bc_plr_bytes(&r, (uint32_t)name, &p, &len) == 0 && len == 20 && p[0] == 'x');
    BC_CHECK(bc_plr_bytes(&r, (uint32_t)bc_plr_dict_get(&r, 0, "blob"), &p, &len) == 0 && len == 300);
    BC_CHECK(bc_plr_dict_get(&r, 0, "missing") == -1);
    BC_CHECK(bc_plr_init(&r, pl_resp, sizeof pl_resp - 1) != 0 ||
             bc_plr_dict_get(&r, 0, "eventPort") < 0);           /* cut trailer */
    BC_CHECK(bc_plr_init(&r, pl_setup, sizeof pl_setup) == 0);
    arr = bc_plr_dict_get(&r, 0, "streams");
    s0 = bc_plr_array_get(&r, (uint32_t)arr, 0);
    BC_CHECK(bc_plr_get_int(&r, (uint32_t)s0, "streamConnectionID", &v) == 0 && v == 1234567890123LL);
    BC_CHECK(bc_plr_get_int(&r, (uint32_t)s0, "isMedia", &v) == 0 && v == 1);
}

int main(void)
{
    test_tlv();
    test_plist_build();
    test_plist_read();
    return bc_test_done();
}

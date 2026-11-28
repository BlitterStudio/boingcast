/* test_ppc_blob.c - the PowerPC block's proving ground. Runs the generated
 * WarpOS PowerPC block (bc_ppc_blob.c) under qemu-ppc: copied and relocated
 * into executable memory the way the Amiga does it, then compared with the C
 * code built normally: the SRP exponentiation, the X25519 / Ed25519
 * operations and the ChaCha20-Poly1305 seal. make test-ppc. */
#define _DEFAULT_SOURCE
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include "../../src/crypto/bc_bignum.h"
#include "../../src/crypto/bc_srp_group.h"
#include "../../src/crypto/ppc/bc_ppc_blob.h"
#include "../../third_party/ed25519/src/ed25519.h"
#include "../../third_party/ed25519/src/x25519_raw.h"
#include "../../src/host/amiga/bc_ppc_kat.h"
#include "../../src/crypto/bc_aead.h"
#include "../../src/crypto/bc_crypto_ref.h"

struct bc_ppc_job { uint32_t op; uint32_t a[7]; };
typedef uint32_t (*entry_fn)(struct bc_ppc_job *);
static entry_fn entry;

/* fill a job (op plus seven arguments) and jump into the block's entry */
static uint32_t call(uint32_t op, uintptr_t a0, uintptr_t a1, uintptr_t a2, uintptr_t a3,
                     uintptr_t a4, uintptr_t a5, uintptr_t a6)
{
    struct bc_ppc_job j = { op, { (uint32_t)a0, (uint32_t)a1, (uint32_t)a2, (uint32_t)a3,
                                  (uint32_t)a4, (uint32_t)a5, (uint32_t)a6 } };
    return entry(&j);
}

/* the modexp hooks the bignum code calls: op 1 builds the table, op 2 runs
 * the exponent; the block answers 1 when all went well */
static void hw_table(void *c, uint32_t *t, const uint32_t *b, const uint32_t *o, const uint32_t *m, uint32_t i, size_t nw)
{
    (void)c;
    if (call(1, (uintptr_t)t, (uintptr_t)b, (uintptr_t)o, (uintptr_t)m, i, nw, 0) != 1) printf("table failed\n");
}
static void hw_run(void *c, uint32_t *acc, const uint32_t *t, const uint8_t *e, size_t n, const uint32_t *m, uint32_t i, size_t nw)
{
    (void)c;
    if (call(2, (uintptr_t)acc, (uintptr_t)t, (uintptr_t)e, n, (uintptr_t)m, i, nw) != 1) printf("run failed\n");
}

int main(void)
{
    static uint32_t table[16 * BC_BN_MAXW];
    uint32_t base[BC_SRP_NW], one[BC_SRP_NW] = { 1 }, r1[BC_SRP_NW], r2[BC_SRP_NW];
    uint8_t e[132], seed[32], pub1[32], pub2[32], priv[64], sig1[64], sig2[64], x1[32], x2[32], msg[200];
    bc_kernels k;
    bc_modexp_hw hw = { 0, "PowerPC", hw_table, hw_run };
    /* away from 0, so that a missed relocation cannot work by chance */
    uint8_t *mem = mmap((void *)0x10000000, 1 << 20, PROT_READ | PROT_WRITE | PROT_EXEC,
                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    size_t i;
    int fails = 0, round;

    if (mem == MAP_FAILED) { printf("FAIL mmap\n"); return 1; }
    bc_ppc_place(mem + 0x2000, (const uint8_t *)bc_ppc_blob, bc_ppc_blob_len, bc_ppc_relocs, bc_ppc_nrelocs);
    __builtin___clear_cache((char *)mem, (char *)mem + 0x2000 + bc_ppc_blob_len);
    entry = (entry_fn)(void *)(mem + 0x2000);
    /* op 3 is the hello: the block must answer "Boin" (0x426f696e) */
    if (call(3, 0, 0, 0, 0, 0, 0, 0) != 0x426f696eUL) { printf("FAIL identity\n"); return 1; }

    memset(&k, 0, sizeof k);
    k.mont_mul = bc_mont_mul_c;
    for (round = 0; round < 3; round++) {
        size_t len = round == 0 ? 32 : round == 1 ? 64 : 132;
        for (i = 0; i < BC_SRP_NW; i++) base[i] = (uint32_t)(0x9e3779b9UL * (i + 7 + round));
        base[BC_SRP_NW - 1] &= 0x7fffffffUL;
        for (i = 0; i < len; i++) e[i] = (uint8_t)(i * 37 + round * 11 + 1);
        k.modexp_hw = NULL;
        bc_bn_modexp_mont(&k, r1, base, e, len, bc_srp_N, BC_SRP_M0INV, one, BC_SRP_NW, table, NULL, NULL);
        k.modexp_hw = &hw;
        bc_bn_modexp_mont(&k, r2, base, e, len, bc_srp_N, BC_SRP_M0INV, one, BC_SRP_NW, table, NULL, NULL);
        if (memcmp(r1, r2, sizeof r1)) { printf("FAIL modexp %u bytes\n", (unsigned)len); fails++; }
    }

    memset(pub1, 0, sizeof pub1);
    for (round = 0; round < 4; round++) {
        for (i = 0; i < 32; i++) seed[i] = (uint8_t)(i * 13 + round * 71 + 3);
        for (i = 0; i < sizeof msg; i++) msg[i] = (uint8_t)(i ^ (round * 5));
        /* X25519 with the base point, then with that result as the point */
        x25519_base(x1, seed);
        call(4, (uintptr_t)x2, (uintptr_t)seed, 0, 0, 0, 0, 0);
        if (memcmp(x1, x2, 32)) { printf("FAIL x25519 base\n"); fails++; }
        memcpy(pub2, x1, 32);
        x25519_scalarmult(x1, seed, pub2);
        call(4, (uintptr_t)x2, (uintptr_t)seed, (uintptr_t)pub2, 0, 0, 0, 0);
        if (memcmp(x1, x2, 32)) { printf("FAIL x25519\n"); fails++; }
        /* Ed25519 */
        ed25519_create_keypair(pub1, priv, seed);
        call(5, (uintptr_t)pub2, (uintptr_t)seed, 0, 0, 0, 0, 0);
        if (memcmp(pub1, pub2, 32)) { printf("FAIL ed25519 public\n"); fails++; }
        ed25519_sign(sig1, msg, 64 + round * 30, pub1, priv);
        call(6, (uintptr_t)sig2, (uintptr_t)seed, (uintptr_t)msg, 64 + round * 30, 0, 0, 0);
        if (memcmp(sig1, sig2, 64)) { printf("FAIL ed25519 sign\n"); fails++; }
        if (call(7, (uintptr_t)sig1, (uintptr_t)pub1, (uintptr_t)msg, 64 + round * 30, 0, 0, 0) != 1) {
            printf("FAIL ed25519 verify good\n"); fails++;
        }
        sig1[5] ^= 1;
        if (call(7, (uintptr_t)sig1, (uintptr_t)pub1, (uintptr_t)msg, 64 + round * 30, 0, 0, 0) != 2) {
            printf("FAIL ed25519 verify bad\n"); fails++;
        }
    }
    {   /* an audio packet's seal, against the C kernels here */
        static uint8_t d1[1408], d2[1408];
        uint8_t key[32], nonce[12], aad[8], t1[16], t2[16];
        bc_kernels ck;
        bc_aead_packet ap;
        memset(&ck, 0, sizeof ck);
        ck.chacha20_blocks = bc_chacha20_blocks_c;
        ck.poly1305_blocks = bc_poly1305_blocks_c;
        for (i = 0; i < 32; i++) key[i] = (uint8_t)(i * 9 + 2);
        for (i = 0; i < 12; i++) nonce[i] = (uint8_t)(i < 4 ? 0 : i * 3);
        for (i = 0; i < 8; i++) aad[i] = (uint8_t)(0x80 + i);
        for (i = 0; i < sizeof d1; i++) d1[i] = d2[i] = (uint8_t)(i * 11);
        memset(&ap, 0, sizeof ap);
        ap.data = d1; ap.len = sizeof d1; ap.aad = aad; ap.aad_len = 8; ap.tag = t1;
        memcpy(ap.nonce, nonce, 12);
        bc_aead_seal_batch(&ck, key, &ap, 1);
        call(8, (uintptr_t)key, (uintptr_t)nonce, (uintptr_t)aad, 8, (uintptr_t)d2, sizeof d2, (uintptr_t)t2);
        if (memcmp(d1, d2, sizeof d1) || memcmp(t1, t2, 16)) { printf("FAIL aead seal\n"); fails++; }
    }
    {   /* the known answers the Amiga checks the block against */
        static const uint32_t one1[BC_SRP_NW] = { 1 };
        uint8_t ee[16], s2[32], msg2[100], out[64];
        for (i = 0; i < BC_SRP_NW; i++) base[i] = (uint32_t)(0x9e3779b9UL * (i + 3));
        base[BC_SRP_NW - 1] &= 0x7fffffffUL;
        for (i = 0; i < 16; i++) ee[i] = (uint8_t)(i * 29 + 5);
        k.modexp_hw = &hw;
        bc_bn_modexp_mont(&k, r2, base, ee, 16, bc_srp_N, BC_SRP_M0INV, one1, BC_SRP_NW, table, NULL, NULL);
        if (memcmp(r2, kat_modexp, sizeof r2)) { printf("FAIL kat modexp\n"); fails++; }
        for (i = 0; i < 32; i++) s2[i] = (uint8_t)(i * 7 + 1);
        for (i = 0; i < 100; i++) msg2[i] = (uint8_t)(i * 3);
        call(5, (uintptr_t)out, (uintptr_t)s2, 0, 0, 0, 0, 0);
        if (memcmp(out, kat_ed_pub, 32)) { printf("FAIL kat ed pub\n"); fails++; }
        call(6, (uintptr_t)out, (uintptr_t)s2, (uintptr_t)msg2, 100, 0, 0, 0);
        if (memcmp(out, kat_ed_sig, 64)) { printf("FAIL kat ed sig\n"); fails++; }
        s2[0] &= 248; s2[31] &= 127; s2[31] |= 64;
        call(4, (uintptr_t)out, (uintptr_t)s2, 0, 0, 0, 0, 0);
        if (memcmp(out, kat_x_pub, 32)) { printf("FAIL kat x pub\n"); fails++; }
    }
    printf("%s: PowerPC block %lu bytes, %lu relocations; modexp, X25519, Ed25519, ChaCha20-Poly1305\n",
           fails ? "FAIL" : "ok", bc_ppc_blob_len, bc_ppc_nrelocs);
    return fails != 0;
}

/* test_ed25519.c - Ed25519 taken apart step by step, to find which part goes
 * wrong on a given compiler/CPU: hash, base-point multiply, scalar reduce,
 * muladd, sign, verify. The numbered checks point straight at the culprit.
 * Expected values from pyca/cryptography and Python ints. */
#include "bc_test.h"
#include "../src/crypto/bc_hash.h"
#include "../third_party/ed25519/src/ed25519.h"
#include "../third_party/ed25519/src/ge.h"
#include "../third_party/ed25519/src/sc.h"
#include "vectors_edsteps.h"

int main(void)
{
    uint8_t h[64], a[32], pub[32], big[64], out[32], sig[64], priv[64];
    ge_p3 A;
    static const uint8_t msg[9] = { 'B', 'o', 'i', 'n', 'g', 'C', 'a', 's', 't' };

    bc_sha512(es_seed, 32, h);
    BC_CHECK_MEM(h, es_hash, 64);                       /* 1 SHA-512 */
    memcpy(a, h, 32);
    a[0] &= 248; a[31] &= 63; a[31] |= 64;
    BC_CHECK_MEM(a, es_scalar, 32);                     /* 2 clamp */
    ge_scalarmult_base(&A, a);
    ge_p3_tobytes(pub, &A);
    BC_CHECK_MEM(pub, es_pub, 32);                      /* 3 base-point multiply */
    memcpy(big, es_big, 64);
    sc_reduce(big);
    BC_CHECK_MEM(big, es_red, 32);                      /* 4 scalar reduce */
    sc_muladd(out, es_x, es_y, es_z);
    BC_CHECK_MEM(out, es_mad, 32);                      /* 5 scalar muladd */
    ed25519_create_keypair(pub, priv, es_seed);
    BC_CHECK_MEM(pub, es_pub, 32);                      /* 6 keypair */
    ed25519_sign(sig, msg, 9, pub, priv);
    BC_CHECK_MEM(sig, es_sig, 32);                      /* 7 signature R */
    BC_CHECK_MEM(sig + 32, es_sig + 32, 32);            /* 8 signature S */
    BC_CHECK(ed25519_verify(es_sig, msg, 9, es_pub) == 1);       /* 9 verify good */
    sig[0] ^= 1;
    BC_CHECK(ed25519_verify(sig, msg, 9, es_pub) == 0);          /* 10 verify bad */
    return bc_test_done();
}

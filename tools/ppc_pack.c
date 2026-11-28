/* ppc_pack.c - writes BoingCast.ppc (see src/crypto/ppc/bc_ppc_blob.h) from
 * the generated bc_ppc_blob.c: magic, ABI, length, relocation count, the
 * code words, then the relocation pairs, all big-endian as the Amiga likes
 * it. Built and run on the build machine. */
#include <stdio.h>
#include "../src/crypto/ppc/bc_ppc_blob.h"

/* one 32-bit word, big-endian, byte by byte */
static void be32(FILE *f, unsigned long v)
{
    putc((int)(v >> 24) & 255, f); putc((int)(v >> 16) & 255, f);
    putc((int)(v >> 8) & 255, f); putc((int)v & 255, f);
}

int main(int argc, char **argv)
{
    FILE *f;
    unsigned long i;
    if (argc != 2 || !(f = fopen(argv[1], "wb"))) {
        fprintf(stderr, "usage: ppc_pack <BoingCast.ppc>\n");
        return 1;
    }
    be32(f, BC_PPC_MAGIC); be32(f, BC_PPC_ABI); be32(f, bc_ppc_blob_len); be32(f, bc_ppc_nrelocs);
    for (i = 0; i < bc_ppc_blob_len / 4; i++) be32(f, bc_ppc_blob[i]);
    for (i = 0; i < bc_ppc_nrelocs; i++) { be32(f, bc_ppc_relocs[i][0]); be32(f, bc_ppc_relocs[i][1]); }
    return fclose(f) != 0;
}

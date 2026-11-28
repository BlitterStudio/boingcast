/* bc_ppc_blob.h - the PowerPC code of bc_ppc_main.c, as words.
 *
 * The co-pilot's payload: a self-contained PowerPC block that the 68k
 * copies into place, patches up and hands to WarpOS. No ELF loader, no
 * runtime linker, just bytes and a relocation list. */
#ifndef BC_PPC_BLOB_H
#define BC_PPC_BLOB_H

#include "../../core/bc_types.h"

extern const uint32_t bc_ppc_blob[];
extern const unsigned long bc_ppc_blob_len;   /* bytes */
/* Absolute relocations: { type << 24 | offset, value for address 0 }, with
 * type 1 ADDR32, 4 ADDR16_LO, 5 ADDR16_HI, 6 ADDR16_HA. */
extern const uint32_t bc_ppc_relocs[][2];
extern const unsigned long bc_ppc_nrelocs;

/* BoingCast.ppc, the file the Amiga loads it from (all big-endian):
 * "BCPP", the job ABI version, the block length, the number of
 * relocations, the block, the relocations. */
#define BC_PPC_MAGIC 0x42435050UL
#define BC_PPC_ABI   1

/* Copy a block to mem and relocate it there (mem 32-byte aligned). */
void bc_ppc_place(uint8_t *mem, const uint8_t *blob, unsigned long len,
                  const uint32_t (*rel)[2], unsigned long nrel);

#endif

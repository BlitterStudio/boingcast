/* bc_ppc_place.c - copy the PowerPC block and apply its relocations; plain
 * C, shared by the 68k loader and the qemu-ppc test. A relocation's value
 * is stored, not read from the block: an ADDR16_HA field alone does not
 * give back the address it was made from.
 *
 * A linker's last step, in twenty lines: copy the bytes, then poke the
 * load address into every spot the table names, big-endian. */
#include "bc_ppc_blob.h"

void bc_ppc_place(uint8_t *mem, const uint8_t *blob, unsigned long len,
                  const uint32_t (*rel)[2], unsigned long nrel)
{
    uint32_t base = (uint32_t)(uintptr_t)mem;
    unsigned long i;
    for (i = 0; i < len; i++)
        mem[i] = blob[i];
    /* ADDR32 writes 4 bytes, the ADDR16 types 2 (HA rounds for the signed
     * low half that follows it); unknown types are skipped */
    for (i = 0; i < nrel; i++) {
        uint32_t type = rel[i][0] >> 24, off = rel[i][0] & 0xffffffUL;
        uint32_t v = rel[i][1] + base;
        if (off + (type == 1 ? 4UL : 2UL) > len)   /* ADDR32 needs 4 bytes, ADDR16 2 */
            continue;
        uint8_t *p = mem + off;
        switch (type) {
        case 1: p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; break;
        case 4: p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; break;
        case 5: p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); break;
        case 6: v = (v + 0x8000UL) >> 16; p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; break;
        }
    }
}

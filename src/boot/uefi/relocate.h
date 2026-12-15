#ifndef __RELOCATE_H__
#define __RELOCATE_H__

/* relocate.h - the kernel's relocations applied (K135): the kernel is
 * linked position-independent at the window's address, and carries one
 * R_X86_64_RELATIVE relocation for each address it holds as data. To
 * run it `Slide` bytes higher in virtual memory, each of those words
 * gets `Slide` added.
 *
 * Self-contained - no firmware, no library - so the code that boots is
 * the code the host tests run, from both loaders (the BIOS one's
 * stage2/elf.c too since K135's BIOS step, k135-bios-1) (bootloader/tests/relocate_test.c, built
 * 32-bit as stage 2's tests are: everything here is offsets, never a
 * 64-bit pointer).
 *
 * Nothing is written until everything is checked: one table of RELA
 * entries, every entry R_X86_64_RELATIVE with no symbol, every word it
 * names inside the image. And each word must hold its addend already:
 * the kernel is linked with -z apply-dynamic-relocs, so the file holds
 * the linked addresses - a loader that finds anything else has found
 * the wrong table, or a damaged kernel, and stops before it runs it. */

#include <stdint.h>
/* The BIOS loader's stage 2 has its own Elf64_Phdr (stage2's elf.h, the
 * same fields), and says so: two definitions of one type do not build. */
#ifndef RELOCATE_HAVE_ELF64
#include "elf64.h"
#endif

#define PT_DYNAMIC          2
#define DT_NULL             0
#define DT_PLTRELSZ         2
#define DT_RELA             7
#define DT_RELASZ           8
#define DT_RELAENT          9
#define DT_REL              17
#define DT_RELSZ            18
#define DT_JMPREL           23
#define R_X86_64_RELATIVE   8

typedef struct {
    int64_t  d_tag;
    uint64_t d_val;
} Elf64_Dyn;

typedef struct {
    uint64_t r_offset;          /* the linked virtual address of the word */
    uint64_t r_info;            /* symbol << 32 | type */
    int64_t  r_addend;          /* the linked address it holds */
} Elf64_Rela;

typedef char Elf64DynSizeCheck[(sizeof(Elf64_Dyn) == 16) ? 1 : -1];
typedef char Elf64RelaSizeCheck[(sizeof(Elf64_Rela) == 24) ? 1 : -1];

static uint64_t RelocLoad64(const uint8_t *At)
{
    uint64_t V = 0;
    for (int i = 7; i >= 0; i--) V = (V << 8) | At[i];
    return V;
}

static void RelocStore64(uint8_t *At, uint64_t V)
{
    for (int i = 0; i < 8; i++) { At[i] = (uint8_t)V; V >>= 8; }
}

/* Whether [Address, Address + Length) lies inside the image, which is
 * linked at Linked and Size bytes long. With no addition that wraps. */
static int RelocInside(uint64_t Address, uint64_t Length, uint64_t Linked, uint64_t Size)
{
    return Address >= Linked && Length <= Size && Address - Linked <= Size - Length;
}

/* The kernel's relocations applied to Image - Size bytes, as they will
 * run, linked at virtual address Linked - for a move of Slide bytes up.
 * Phdrs are the file's Count program headers. Returns 0 and the number
 * applied in *Applied, or why not (nothing written then). A kernel with
 * no PT_DYNAMIC has nothing to apply: Count 0. */
static const char *RelocateKernel(uint8_t *Image, uint64_t Linked, uint64_t Size,
                                  const Elf64_Phdr *Phdrs, uint16_t Count,
                                  uint64_t Slide, uint64_t *Applied)
{
    *Applied = 0;
    const Elf64_Phdr *Dynamic = 0;
    for (uint16_t i = 0; i < Count; i++) {
        if (Phdrs[i].p_type != PT_DYNAMIC) continue;
        if (Dynamic) return "two PT_DYNAMIC headers";
        Dynamic = &Phdrs[i];
    }
    if (!Dynamic) return 0;
    if (!RelocInside(Dynamic->p_vaddr, Dynamic->p_memsz, Linked, Size))
        return "its dynamic table is outside the image";

    uint64_t Rela = 0, RelaSize = 0, RelaEntry = 0;
    int HaveRela = 0, Ended = 0;
    uint64_t At = Dynamic->p_vaddr - Linked;
    for (uint64_t n = 0; n + sizeof(Elf64_Dyn) <= Dynamic->p_memsz; n += sizeof(Elf64_Dyn)) {
        int64_t Tag = (int64_t)RelocLoad64(Image + At + n);
        uint64_t Value = RelocLoad64(Image + At + n + 8);
        if (Tag == DT_NULL) { Ended = 1; break; }
        switch (Tag) {
        case DT_RELA:    Rela = Value; HaveRela = 1; break;
        case DT_RELASZ:  RelaSize = Value; break;
        case DT_RELAENT: RelaEntry = Value; break;
        /* Other tables: relocations this loader does not apply. */
        case DT_REL: case DT_RELSZ: case DT_JMPREL: case DT_PLTRELSZ:
            if (Value) return "it has relocations other than RELA (REL or PLT)";
            break;
        default: break;
        }
    }
    if (!Ended) return "its dynamic table has no end";
    if (!HaveRela || RelaSize == 0) return 0;
    if (RelaEntry != sizeof(Elf64_Rela)) return "its RELA entries are not 24 bytes";
    if (RelaSize % sizeof(Elf64_Rela)) return "its RELA table is not a whole number of entries";
    if (!RelocInside(Rela, RelaSize, Linked, Size)) return "its RELA table is outside the image";

    /* Check every entry, then write: never half a kernel moved. */
    const uint8_t *Table = Image + (Rela - Linked);
    uint64_t Entries = RelaSize / sizeof(Elf64_Rela);
    for (int Write = 0; Write < 2; Write++) {
        for (uint64_t i = 0; i < Entries; i++) {
            const uint8_t *E = Table + i * sizeof(Elf64_Rela);
            uint64_t Offset = RelocLoad64(E), Info = RelocLoad64(E + 8), Addend = RelocLoad64(E + 16);
            if (!Write) {
                if ((Info & 0xFFFFFFFFu) != R_X86_64_RELATIVE || (Info >> 32) != 0)
                    return "a relocation is not R_X86_64_RELATIVE";
                if (!RelocInside(Offset, 8, Linked, Size))
                    return "a relocation names a word outside the image";
                /* Up to the image's end rounded up to a page: the
                 * kernel's own __kernel_end is there, page-aligned past
                 * its .bss - an address that moves with it. */
                if (!RelocInside(Addend, 0, Linked, (Size + 0xFFF) & ~(uint64_t)0xFFF))
                    return "a relocation's address is outside the image";
                if (RelocLoad64(Image + (Offset - Linked)) != Addend)
                    return "a relocated word does not hold its linked address";
            } else {
                RelocStore64(Image + (Offset - Linked), Addend + Slide);
            }
        }
    }
    *Applied = Entries;
    return 0;
}

#endif /* __RELOCATE_H__ */

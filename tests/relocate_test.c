/* relocate_test.c - the kernel's relocations (TheTaaJ K135): the UEFI
 * loader's relocate.h, pure C, run here with stage 2's compiler (32-bit:
 * relocate.h works in offsets, never 64-bit pointers).
 *
 * A small image made here for each way a table is refused, and - when
 * the build gives its kernel (KERNEL=) - the real one, loaded as the
 * UEFI loader loads it and moved 64 MiB up. */

#include "harness.h"
#include "../src/boot/uefi/relocate.h"

#define LINKED  0xFFFFFFFF80100000ull   /* where the made image is linked */
#define SIZE    0x2000u
#define DYN_AT  0x1000u                 /* the dynamic table, in the image */
#define RELA_AT 0x1100u                 /* the RELA table */
#define WORDS   4                       /* the words it relocates, at 0x100 + 8 i */
#define SLIDE   0x40000000ull           /* 1 GiB */

static uint8_t Image[SIZE];
static Elf64_Phdr Phdrs[2];

static void put64(uint32_t at, uint64_t v) { RelocStore64(Image + at, v); }
static uint64_t get64(uint32_t at) { return RelocLoad64(Image + at); }

/* A good image: PT_LOAD over all of it, PT_DYNAMIC at DYN_AT naming a
 * RELA table of WORDS entries, each word holding its linked address. */
static void good(void)
{
    set_bytes(Image, 0, SIZE);
    set_bytes(Phdrs, 0, sizeof Phdrs);
    Phdrs[0].p_type = PT_LOAD;
    Phdrs[0].p_vaddr = LINKED;
    Phdrs[0].p_memsz = SIZE;
    Phdrs[1].p_type = PT_DYNAMIC;
    Phdrs[1].p_vaddr = LINKED + DYN_AT;
    Phdrs[1].p_memsz = 5 * sizeof(Elf64_Dyn);
    uint32_t d = DYN_AT;
    put64(d, DT_RELA);    put64(d + 8, LINKED + RELA_AT); d += 16;
    put64(d, DT_RELASZ);  put64(d + 8, WORDS * sizeof(Elf64_Rela)); d += 16;
    put64(d, DT_RELAENT); put64(d + 8, sizeof(Elf64_Rela)); d += 16;
    put64(d, DT_NULL);    put64(d + 8, 0);
    for (uint32_t i = 0; i < WORDS; i++) {
        uint32_t e = RELA_AT + i * sizeof(Elf64_Rela);
        uint64_t target = 0x800 + 0x40 * i;              /* what the word points to */
        put64(e, LINKED + 0x100 + 8 * i);
        put64(e + 8, R_X86_64_RELATIVE);
        put64(e + 16, LINKED + target);
        put64(0x100 + 8 * i, LINKED + target);
    }
}

static const char *relocate(uint64_t slide, uint64_t *applied)
{
    return RelocateKernel(Image, LINKED, SIZE, Phdrs, 2, slide, applied);
}

/* Refused with WHY, and not one byte of the image changed. */
static void refused(const char *what, const char *why)
{
    static uint8_t Before[SIZE];
    copy_bytes(Before, Image, SIZE);
    uint64_t applied = 99;
    const char *said = relocate(SLIDE, &applied);
    CHECK(said != 0, what);
    if (said) {
        int same = 1;
        for (uint32_t i = 0; why[i]; i++) if (said[i] != why[i]) { same = 0; break; }
        if (!same) { out("  (said: "); out(said); out(")\n"); }
        CHECK(same, what);
    }
    CHECK(applied == 0, "a refused table counted as applied");
    CHECK(same_bytes(Before, Image, SIZE), "a refused table changed the image");
}

static void made_images(void)
{
    uint64_t applied;

    good();
    CHECK(relocate(SLIDE, &applied) == 0 && applied == WORDS, "a good table not applied");
    for (uint32_t i = 0; i < WORDS; i++)
        CHECK(get64(0x100 + 8 * i) == LINKED + 0x800 + 0x40 * i + SLIDE, "a word not moved by the slide");
    /* Only those words: the table itself and everything else as they were. */
    CHECK(get64(RELA_AT) == LINKED + 0x100, "the table was changed");

    good();
    CHECK(relocate(0, &applied) == 0 && applied == WORDS, "slide 0 not applied");
    CHECK(get64(0x100) == LINKED + 0x800, "slide 0 changed a word");

    /* No PT_DYNAMIC: nothing to apply (an ET_EXEC kernel). */
    good();
    Phdrs[1].p_type = PT_LOAD + 5;
    CHECK(relocate(SLIDE, &applied) == 0 && applied == 0, "no PT_DYNAMIC: not nothing");

    /* A dynamic table with no RELA: nothing to apply. */
    good();
    put64(DYN_AT, DT_NULL);
    CHECK(relocate(SLIDE, &applied) == 0 && applied == 0, "no DT_RELA: not nothing");

    good(); Phdrs[0] = Phdrs[1];
    refused("two PT_DYNAMIC", "two PT_DYNAMIC headers");
    good(); Phdrs[1].p_vaddr = LINKED + SIZE - 8;
    refused("the dynamic table past the end", "its dynamic table is outside the image");
    good(); Phdrs[1].p_vaddr = LINKED - 0x100;
    refused("the dynamic table before the start", "its dynamic table is outside the image");
    good(); put64(DYN_AT + 48, DT_RELAENT + 100); Phdrs[1].p_memsz = 4 * sizeof(Elf64_Dyn);
    refused("a dynamic table with no DT_NULL", "its dynamic table has no end");
    good(); put64(DYN_AT + 48, DT_JMPREL); put64(DYN_AT + 56, LINKED + 0x1800);
    refused("PLT relocations", "it has relocations other than RELA");
    good(); put64(DYN_AT + 48, DT_REL); put64(DYN_AT + 56, LINKED + 0x1800);
    refused("REL relocations", "it has relocations other than RELA");
    good(); put64(DYN_AT + 40, 16);
    refused("RELA entries of another size", "its RELA entries are not 24 bytes");
    good(); put64(DYN_AT + 24, WORDS * sizeof(Elf64_Rela) - 1);
    refused("a RELA table not whole entries", "its RELA table is not a whole number of entries");
    good(); put64(DYN_AT + 8, LINKED + SIZE - 24);
    refused("the RELA table past the end", "its RELA table is outside the image");
    good(); put64(RELA_AT + 8, 1);                        /* R_X86_64_64 */
    refused("an absolute relocation", "a relocation is not R_X86_64_RELATIVE");
    good(); put64(RELA_AT + 24 + 8, (1ull << 32) | R_X86_64_RELATIVE);
    refused("a relocation with a symbol", "a relocation is not R_X86_64_RELATIVE");
    good(); put64(RELA_AT + 48, LINKED + SIZE - 4);
    refused("a word across the end", "a relocation names a word outside the image");
    good(); put64(RELA_AT + 48, 0x1000);
    refused("a word far outside", "a relocation names a word outside the image");
    good(); put64(RELA_AT + 16, LINKED + SIZE + 0x1000); put64(0x100, LINKED + SIZE + 0x1000);
    refused("an address outside the image", "a relocation's address is outside the image");
    /* An end marker page-aligned past the image (the kernel's
     * __kernel_end): an address that moves with it. SIZE is whole
     * pages, so a page past it is outside; the image's own end is not. */
    good(); put64(RELA_AT + 16, LINKED + SIZE); put64(0x100, LINKED + SIZE);
    CHECK(relocate(SLIDE, &applied) == 0 && get64(0x100) == LINKED + SIZE + SLIDE, "the image's end refused as an address");
    /* The last entry wrong: checked before the first is written. */
    good(); put64(0x100 + 8 * (WORDS - 1), 0);
    refused("a word not holding its linked address", "a relocated word does not hold its linked address");
}

/* The build's kernel, loaded as the UEFI loader loads it - every
 * PT_LOAD at p_vaddr - its relocations applied for a move of 64 MiB,
 * and each relocated word checked against the file. */
static void the_build_s_kernel(const char *path)
{
    uint32_t size;
    uint8_t *file = read_file(path, &size);
    CHECK(file != 0, "the build's kernel could not be read");
    if (!file) return;
    const Elf64_Ehdr *h = (const Elf64_Ehdr *)file;
    const Elf64_Phdr *ph = (const Elf64_Phdr *)(file + (uint32_t)h->e_phoff);
    uint64_t low = ~0ull, high = 0;
    for (uint16_t i = 0; i < h->e_phnum; i++) {
        if (ph[i].p_type != PT_LOAD) continue;
        if (ph[i].p_vaddr < low) low = ph[i].p_vaddr;
        if (ph[i].p_vaddr + ph[i].p_memsz > high) high = ph[i].p_vaddr + ph[i].p_memsz;
    }
    uint32_t span = (uint32_t)(high - low);
    uint8_t *image = allocate(span);
    for (uint16_t i = 0; i < h->e_phnum; i++) {
        if (ph[i].p_type != PT_LOAD) continue;
        copy_bytes(image + (uint32_t)(ph[i].p_vaddr - low), file + (uint32_t)ph[i].p_offset, (uint32_t)ph[i].p_filesz);
    }
    const uint64_t slide = 64ull << 20;
    uint64_t applied = 0;
    const char *why = RelocateKernel(image, low, span, ph, h->e_phnum, slide, &applied);
    if (why) { out("  (the build's kernel: "); out(why); out(")\n"); }
    CHECK(why == 0, "the build's kernel's relocations refused");
    CHECK(h->e_type != 3 || applied > 1000, "the build's kernel (ET_DYN) has hardly any relocations");
    /* Each word it names is its file value plus the slide. */
    const Elf64_Phdr *dyn = 0;
    for (uint16_t i = 0; i < h->e_phnum; i++) if (ph[i].p_type == PT_DYNAMIC) dyn = &ph[i];
    uint32_t wrong = 0;
    if (dyn && applied) {
        uint64_t rela = 0, relasz = 0;
        for (uint32_t n = 0; ; n += 16) {
            uint64_t tag = RelocLoad64(image + (uint32_t)(dyn->p_vaddr - low) + n);
            uint64_t val = RelocLoad64(image + (uint32_t)(dyn->p_vaddr - low) + n + 8);
            if (tag == DT_NULL) break;
            if (tag == DT_RELA) rela = val;
            if (tag == DT_RELASZ) relasz = val;
        }
        for (uint64_t at = 0; at < relasz; at += 24) {
            const uint8_t *e = image + (uint32_t)(rela - low + at);
            uint64_t word = RelocLoad64(e) - low;
            if (RelocLoad64(image + (uint32_t)word) != RelocLoad64(e + 16) + slide) wrong++;
        }
    }
    CHECK(wrong == 0, "a word of the build's kernel not moved by the slide");
    out("  the build's kernel: ");
    out_dec((uint32_t)applied);
    out(" relocations applied for a 64 MiB move\n");
}

void relocate_tests(const char *real_kernel)
{
    made_images();
    if (real_kernel) the_build_s_kernel(real_kernel);
}

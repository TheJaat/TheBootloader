/* elf_test.c - the kernel loader (elf.c), on ELF files made here at the
 * staging address 0x300000, as load_kernel leaves the real one - good
 * ones, and each thing the loader must refuse, by its message - and on
 * the build's own 64-bit kernel, if one is given. */

#include "harness.h"
#include <elf.h>

int load_elf(void);
int usable_memory(unsigned long long base, unsigned long long end);
extern unsigned char g_kernelHead[64];

extern unsigned int g_kernelAddress, g_kernelEnd, g_kernelEntry;
extern unsigned int g_kernelIs64;
extern unsigned long long g_kernelEntry64, g_kernelVirtual;

#define STAGED 0x300000u                   /* elf.c's KERNEL_ELF_READ */
#define WINDOW 0xFFFFFFFF80000000ULL       /* the kernel window */

static uint8_t *const staged = (uint8_t *)STAGED;

/* ---- loading, as stage 2 does it (K130) ------------------------------------ */

/* A 64-bit kernel's file is read where it lies, through kernel_read; a
 * 32-bit one is staged at 0x300000. The tests make each in `file`. */
static uint8_t *file;

/* What load_kernel (vfs.c) does before load_elf: the file's first 64
 * bytes into g_kernelHead - and for a 32-bit kernel, the whole file at
 * 0x300000. */
static int load(void)
{
    copy_bytes(g_kernelHead, file, 64);
    kernel_file = file;
    kernel_file_size = (uint32_t)g_kernelSize;
    kernel_fail_at = -1;
    if (file[4] != 2 && file != staged) {
        copy_bytes(staged, file, (uint32_t)g_kernelSize);
    }
    return load_elf();
}

/* ---- ELF64 ------------------------------------------------------------ */

static Elf64_Header *h64(void) { return (Elf64_Header *)file; }
static Elf64_Phdr *ph64(int i) { return (Elf64_Phdr *)(file + 64 + i * sizeof(Elf64_Phdr)); }

/* A good 64-bit kernel, as the real one is linked: two segments, code
 * and data, at 1 MiB physical, in the kernel window; data has 0x1000
 * bytes of .bss. The file is 0x3000 bytes. */
#define FILE64 0x3000u

static void good64(void)
{
    /* A buffer of its own: after the 32-bit tests `file` is the staging
     * buffer at 3 MiB, where a kernel moved 2 MiB up (K135) would be
     * written over its own file. */
    static uint8_t *file64;
    if (!file64) {
        file64 = allocate(8u << 20);
    }
    file = file64;
    memory_map_default();
    set_bytes(file, 0, FILE64);
    Elf64_Header *h = h64();
    h->e_ident[0] = ELFMAG0; h->e_ident[1] = ELFMAG1; h->e_ident[2] = ELFMAG2; h->e_ident[3] = ELFMAG3;
    h->e_ident[4] = 2;  /* 64-bit */
    h->e_ident[5] = 1;  /* little-endian */
    h->e_ident[6] = 1;
    h->e_type = ET_EXEC;
    h->e_machine = EM_X86_64;
    h->e_version = 1;
    h->e_entry = WINDOW + 0x100010;
    h->e_phoff = 64;
    h->e_ehsize = 64;
    h->e_phentsize = sizeof(Elf64_Phdr);
    h->e_phnum = 2;

    Elf64_Phdr *code = ph64(0);
    code->p_type = PT_LOAD;
    code->p_offset = 0x1000;
    code->p_vaddr = WINDOW + 0x100000;
    code->p_paddr = 0x100000;
    code->p_filesz = code->p_memsz = 0x1000;

    Elf64_Phdr *data = ph64(1);
    data->p_type = PT_LOAD;
    data->p_offset = 0x2000;
    data->p_vaddr = WINDOW + 0x101000;
    data->p_paddr = 0x101000;
    data->p_filesz = 0x1000;
    data->p_memsz = 0x2000;

    for (uint32_t i = 0x1000; i < FILE64; i++) {
        file[i] = (uint8_t)(i * 3 + 1);
    }
    g_kernelSize = FILE64;
    /* Where it goes: garbage first, so that a .bss not zeroed shows. */
    set_bytes((void *)0x100000, 0xAA, 0x4000);
    printed_clear();
}

static void loads_a_good_64_bit_kernel(void)
{
    good64();
    CHECK(load() == 1, "a good 64-bit kernel loads");
    CHECK(g_kernelIs64 == 1, "and is taken for 64-bit");
    CHECK(same_bytes((void *)0x100000, file + 0x1000, 0x2000), "both segments' bytes at their physical places");
    int zero = 1;
    for (uint8_t *p = (uint8_t *)0x102000; p < (uint8_t *)0x103000; p++) {
        zero &= *p == 0;
    }
    CHECK(zero, "the .bss after the data is zeroed");
    CHECK(*(uint8_t *)0x103000 == 0xAA, "and nothing past it is touched");
    CHECK(g_kernelAddress == 0x100000 && g_kernelEnd == 0x103000, "the physical span, .bss included");
    CHECK(g_kernelVirtual == WINDOW + 0x100000, "the lowest segment's virtual address");
    CHECK(g_kernelEntry64 == WINDOW + 0x100010, "the entry, virtual");
}

/* K135: the kernel is linked position-independent (ET_DYN), at the
 * window's address, its file holding the linked addresses: this loader
 * loads it as it loads an executable. */
extern unsigned long long g_kernelSlide, g_kernelMoved;

static void loads_a_position_independent_64_bit_kernel(void)
{
    good64();
    CHECK(load() == 1 && g_kernelSlide == 0, "an executable (ET_EXEC) is never moved virtually");
    good64();
    h64()->e_type = ET_DYN;
    CHECK(load() == 1, "a position-independent kernel (ET_DYN) is loaded");
    /* K135's BIOS step (k135-bios-1): and run at a random 2 MiB step up,
     * all of it still in the window's gigabyte, the entry and the
     * lowest address handed over moved with it; its bytes are where
     * they were. */
    CHECK(g_kernelSlide != 0 && g_kernelSlide % 0x200000 == 0, "moved virtually by a whole number of 2 MiB pages, never 0");
    CHECK(g_kernelEnd + g_kernelSlide <= 0x40000000u, "all of it still inside the window's gigabyte");
    CHECK(g_kernelVirtual == WINDOW + 0x100000 + g_kernelSlide && g_kernelEntry64 == WINDOW + 0x100010 + g_kernelSlide,
          "its lowest address and entry moved with it");
    CHECK(g_kernelAddress == 0x100000 && g_kernelMoved == 0, "its bytes at their linked place");
    CHECK(printed_contains("Its addresses moved up"), "and it says so");
    /* Random: forty loads do not all land on one step. */
    unsigned long long first = g_kernelSlide;
    int differ = 0;
    for (int i = 0; i < 40 && !differ; i++) {
        good64();
        h64()->e_type = ET_DYN;
        differ = load() == 1 && g_kernelSlide != first;
    }
    CHECK(differ, "a different step on another load");
    /* Identity-mapped segments cannot move: not slid either. */
    good64();
    h64()->e_type = ET_DYN;
    ph64(0)->p_vaddr = 0x100000;
    ph64(1)->p_vaddr = 0x101000;
    h64()->e_entry = 0x100010;
    CHECK(load() == 1 && g_kernelSlide == 0 && g_kernelEntry64 == 0x100010, "an identity-mapped ET_DYN kernel is not moved");
}

static void loads_an_identity_mapped_64_bit_kernel(void)
{
    good64();
    ph64(0)->p_vaddr = 0x100000;
    ph64(1)->p_vaddr = 0x101000;
    h64()->e_entry = 0x100010;
    CHECK(load() == 1, "linked at its physical address is allowed too");
}

/* Each way a 64-bit kernel is refused: what is changed from good64, and
 * the message that must say why. */
static void refuses64(const char *what, const char *message)
{
    int loaded = load();
    if (loaded != 0) {
        out("  (refusal expected: ");
        out(what);
        out(")\n");
    }
    CHECK(loaded == 0, what);
    if (!printed_contains(message)) {
        out("  (expected message: ");
        out(message);
        out(")\n");
    }
    CHECK(printed_contains(message), what);
}

static void refuses_bad_64_bit_kernels(void)
{
    good64(); file[1] = 'X';
    refuses64("not an ELF file", "Not an ELF file");
    good64(); h64()->e_ident[5] = 2;
    refuses64("big-endian", "Not little-endian");
    good64(); h64()->e_machine = 183;
    refuses64("an AArch64 kernel", "Not an x86_64 ELF");
    good64(); h64()->e_type = ET_REL;
    refuses64("an object file (ET_REL)", "Not an executable ELF");
    good64(); h64()->e_phnum = 0;
    refuses64("no program headers", "Bad program header table");
    good64(); h64()->e_phentsize = 32;
    refuses64("program headers smaller than Elf64_Phdr", "Bad program header table");
    good64(); h64()->e_phoff = FILE64 - 64;
    refuses64("program headers past the file's end", "Program headers run past end of file");
    good64(); ph64(0)->p_paddr = 0x80000; ph64(0)->p_vaddr = WINDOW + 0x80000;
    refuses64("a segment below 1 MiB, on the loader", "outside 1 MiB .. 1 GiB");
    good64(); ph64(1)->p_memsz = 0x40000000;
    refuses64("a segment reaching past 1 GiB, the kernel window's end", "outside 1 MiB .. 1 GiB");
    good64(); ph64(1)->p_paddr = 0xFFFFFFFFFFFFF000ULL;
    refuses64("a segment whose end wraps past 2^64", "outside 1 MiB .. 1 GiB");
    good64(); ph64(0)->p_vaddr = 0xFFFF800000100000ULL;
    refuses64("a segment neither identity- nor window-mapped", "neither identity- nor window-mapped");
    good64(); ph64(1)->p_filesz = 0x3000;
    refuses64("p_filesz > p_memsz", "Segment runs past end of file");
    good64(); ph64(1)->p_offset = FILE64 - 0x800;
    refuses64("a segment's bytes past the file's end", "Segment runs past end of file");
    good64(); ph64(0)->p_type = PT_NOTE; ph64(1)->p_type = PT_NOTE;
    refuses64("no PT_LOAD at all", "No loadable segments");
    good64(); h64()->e_entry = WINDOW + 0x200000;
    refuses64("an entry outside every segment", "e_entry is outside");
    /* A program header table at an offset so large that offset + its
     * size wraps past 2^64 - small again - and passes the check against
     * the file's size. */
    good64(); h64()->e_phoff = 0xFFFFFFFFFFFFFFC0ULL;
    refuses64("e_phoff + the table wrapping past 2^64", "Program headers run past end of file");
    /* The same for a segment's bytes. */
    good64(); ph64(0)->p_offset = 0xFFFFFFFFFFFFF800ULL;
    refuses64("p_offset + p_filesz wrapping past 2^64", "Segment runs past end of file");
}

/* ---- ELF32: the 32-bit kernel, still loaded as before ------------------ */

static Elf32_Header *h32(void) { return (Elf32_Header *)staged; }
static Elf32_Phdr *ph32(int i) { return (Elf32_Phdr *)(staged + 52 + i * sizeof(Elf32_Phdr)); }

#define FILE32 0x2000u

static void good32(void)
{
    file = staged; /* a 32-bit kernel is staged: made where it is read */
    memory_map_default();
    set_bytes(staged, 0, FILE32);
    Elf32_Header *h = h32();
    h->e_ident[0] = ELFMAG0; h->e_ident[1] = ELFMAG1; h->e_ident[2] = ELFMAG2; h->e_ident[3] = ELFMAG3;
    h->e_ident[4] = 1;
    h->e_ident[5] = 1;
    h->e_ident[6] = 1;
    h->e_type = ET_EXEC;
    h->e_machine = EM_386;
    h->e_version = 1;
    h->e_entry = 0x101000;
    h->e_phoff = 52;
    h->e_ehsize = 52;
    h->e_phentsize = sizeof(Elf32_Phdr);
    h->e_phnum = 1;
    Elf32_Phdr *p = ph32(0);
    p->p_type = PT_LOAD;
    p->p_offset = 0x1000;
    p->p_vaddr = p->p_paddr = 0x100000;
    p->p_filesz = 0x1000;
    p->p_memsz = 0x1800;
    for (uint32_t i = 0x1000; i < FILE32; i++) {
        staged[i] = (uint8_t)(i * 5 + 3);
    }
    g_kernelSize = FILE32;
    set_bytes((void *)0x100000, 0xAA, 0x2000);
    printed_clear();
}

static void loads_and_refuses_32_bit_kernels(void)
{
    good32();
    CHECK(load() == 1 && g_kernelIs64 == 0, "a good 32-bit kernel loads, as 32-bit");
    CHECK(same_bytes((void *)0x100000, staged + 0x1000, 0x1000), "its bytes");
    CHECK(*(uint8_t *)0x101000 == 0 && *(uint8_t *)0x1017FF == 0 && *(uint8_t *)0x101800 == 0xAA, "its .bss zeroed, no more");
    CHECK(g_kernelAddress == 0x100000 && g_kernelEnd == 0x101800 && g_kernelEntry == 0x101000, "its span and entry");

    good32(); h32()->e_machine = EM_X86_64;
    refuses64("a 32-bit file for x86_64", "Not an i386 ELF");
    good32(); ph32(0)->p_paddr = 0x2FF000;
    refuses64("a segment over the staging buffer", "overlaps the ELF staging buffer");
    good32(); ph32(0)->p_paddr = 0xFFFFF000;
    refuses64("a segment whose end wraps past 4 GiB", "Segment address overflows");
    good32(); h32()->e_entry = 0x200000;
    refuses64("an entry outside the image", "e_entry is outside");
    /* Wrapping past 4 GiB, as for ELF64 above. */
    good32(); h32()->e_phoff = 0xFFFFFFF0u;
    refuses64("e_phoff + the table wrapping past 4 GiB", "Program headers run past end of file");
    good32(); ph32(0)->p_offset = 0xFFFFF800u;
    refuses64("p_offset + p_filesz wrapping past 4 GiB", "Segment runs past end of file");
}

/* ---- any size, anywhere usable (K130) ------------------------------------------ */

/* Past the old wall: a 4 MiB segment at 8 MiB physical, from a file of
 * 4 MiB and more - which could be neither staged at 3 MiB nor loaded
 * below it before. */
static void loads_a_kernel_past_the_old_3_mib_wall(void)
{
    good64();
    const uint32_t size = 4u << 20;
    Elf64_Phdr *big = ph64(1);
    big->p_offset = 0x2000;
    big->p_paddr = 8u << 20;
    big->p_vaddr = WINDOW + (8u << 20);
    big->p_filesz = size;
    big->p_memsz = size + 0x1000;
    for (uint32_t i = 0; i < size; i++) {
        file[0x2000 + i] = (uint8_t)(i * 7 + (i >> 12));
    }
    g_kernelSize = (int)(0x2000 + size);
    set_bytes((void *)(8u << 20), 0xAA, size + 0x2000);
    kernel_reads = 0;
    CHECK(load() == 1, "a kernel with a 4 MiB segment at 8 MiB loads");
    CHECK(same_bytes((void *)(8u << 20), file + 0x2000, size), "every byte of it, read from the file to its place");
    CHECK(*(uint8_t *)((8u << 20) + size) == 0 && *(uint8_t *)((8u << 20) + size + 0xFFF) == 0
              && *(uint8_t *)((8u << 20) + size + 0x1000) == 0xAA,
          "its .bss zeroed, and nothing past it");
    CHECK(g_kernelEnd == (8u << 20) + size + 0x1000, "the kernel's end, for the memory map and the ramdisk");
    CHECK(kernel_reads <= 2 + 2, "a read per program header and per segment - no staging copy");
}

extern unsigned long long g_kernelMoved;
extern unsigned long long g_kernelRelocated;

/* A hole at 1 MiB + 4 KiB, where good64's data segment is linked. */
static const MemoryRegion holed[] = {
    { 0, 0x9FC00, 1 },
    { 0x100000, 0x1000, 1 },
    { 0x101000, 0x1000, 2 },
    { 0x102000, 0x1FEFE000, 1 },
};

static void refuses_a_segment_outside_usable_memory(void)
{
    /* Linked at its physical address, a kernel cannot be moved: the
     * hole is a refusal. */
    good64();
    ph64(0)->p_vaddr = 0x100000;
    ph64(1)->p_vaddr = 0x101000;
    h64()->e_entry = 0x100010;
    memory_map(holed, 4);
    printed_clear();
    CHECK(load() == 0 && printed_contains("not all in usable memory, refusing"),
          "an identity-mapped segment over reserved memory is refused");

    /* In the window, with nowhere 2 MiB steps up to go. */
    good64();
    const MemoryRegion small[] = { { 0, 0x9FC00, 1 }, { 0x100000, 0x1800, 1 } };
    memory_map(small, 2);
    printed_clear();
    CHECK(load() == 0 && printed_contains("or any 2 MiB step up"), "one past the end of memory, and no room higher");
    CHECK(*(uint8_t *)0x100000 == 0xAA, "a refused kernel writes nothing");
}

/* K135 on the BIOS path: a window kernel whose linked place is not all
 * usable goes to the first 2 MiB step up where it is - as the UEFI
 * loader does. Before, this machine could not boot TheTaaJ. */
static void moves_a_kernel_whose_place_is_taken(void)
{
    good64();
    memory_map(holed, 4);
    set_bytes((void *)0x300000, 0xAA, 0x4000);
    kernel_reads = 0;
    CHECK(load() == 1, "a window kernel over a hole loads");
    CHECK(printed_contains("the kernel moved up"), "and says it moved");
    CHECK(g_kernelMoved == 0x200000, "2 MiB up: the first step where it all fits");
    CHECK(same_bytes((void *)0x300000, file + 0x1000, 0x2000), "both segments' bytes 2 MiB above their linked places");
    CHECK(*(uint8_t *)0x302000 == 0 && *(uint8_t *)0x302FFF == 0 && *(uint8_t *)0x303000 == 0xAA,
          "its .bss zeroed, nothing past it");
    CHECK(*(uint8_t *)0x100000 == 0xAA && *(uint8_t *)0x101000 == 0xAA, "nothing written at the linked place");
    CHECK(g_kernelAddress == 0x300000 && g_kernelEnd == 0x303000, "the span handed over is where it is");
    CHECK(g_kernelVirtual == WINDOW + 0x100000 && g_kernelEntry64 == WINDOW + 0x100010,
          "its virtual addresses are the linked ones");
    CHECK(kernel_reads <= 2 + 2, "still a read per program header and per segment");

    /* Not moved when nothing is in the way. */
    good64();
    CHECK(load() == 1 && g_kernelMoved == 0 && g_kernelAddress == 0x100000, "a free linked place is used as linked");
    CHECK(!printed_contains("moved up"), "and nothing is said");

    /* More loadable segments than are kept: refused, not overrun. */
    good64();
    h64()->e_phnum = 17;
    for (int i = 2; i < 17; i++) {
        *ph64(i) = *ph64(1);
    }
    printed_clear();
    CHECK(load() == 0 && printed_contains("More loadable segments"), "17 loadable segments are refused");
}

static void a_read_error_fails_the_load(void)
{
    good64();
    copy_bytes(g_kernelHead, file, 64);
    kernel_file = file;
    kernel_file_size = FILE64;
    kernel_fail_at = 0x2100; /* in the data segment */
    printed_clear();
    CHECK(load_elf() == 0 && printed_contains("could not be read"), "a segment the disk cannot give is a refusal");
    kernel_fail_at = 70; /* in the first program header */
    printed_clear();
    CHECK(load_elf() == 0 && printed_contains("program header could not be read"), "so is a program header");
    kernel_fail_at = -1;
}

static void usable_memory_follows_the_map(void)
{
    const MemoryRegion map[] = {
        { 0x100000, 0x100000, 1 },  /* 1-2 MiB */
        { 0x200000, 0x100000, 1 },  /* 2-3 MiB, right after: one stretch */
        { 0x400000, 0x100000, 1 },  /* 4-5 MiB, after a gap */
        { 0x480000, 0x1000, 2 },    /* inside it, something else */
    };
    memory_map(map, 4);
    CHECK(usable_memory(0x100000, 0x300000), "two usable regions next to each other count as one");
    CHECK(!usable_memory(0x2FF000, 0x401000), "not across a gap");
    CHECK(usable_memory(0x400000, 0x480000), "up to a reserved region inside a usable one");
    CHECK(!usable_memory(0x47F000, 0x481000), "not over it");
    CHECK(!usable_memory(0x500000, 0x501000), "not past the end");
    CHECK(usable_memory(0x200000, 0x200000), "nothing at all is fine");
    memory_map_default();
}

/* ---- the real kernel ------------------------------------------------------ */

static void the_build_s_kernel(const char *path)
{
    if (!path) {
        out("elf: no real kernel given, its checks skipped\n");
        return;
    }
    uint32_t size = 0;
    uint8_t *real = read_file(path, &size);
    CHECK(real != 0, "the build's kernel can be read");
    if (!real) {
        return;
    }
    memory_map_default();
    uint8_t *kept = file;
    file = real;
    g_kernelSize = (int)size;
    printed_clear();
    CHECK(load() == 1 && g_kernelIs64, "the build's own kernel loads, as 64-bit, read from its file in place");
    /* K135's BIOS step: the build's kernel is position-independent, so
     * it is run at a random step up, its relocations applied for it. */
    CHECK(g_kernelSlide != 0, "the build's kernel is moved virtually (K135)");
    CHECK(g_kernelRelocated > 0, "its relocations were applied");
    CHECK(g_kernelEntry64 == ((Elf64_Header *)real)->e_entry + g_kernelSlide, "its entry is the file's, moved with it");
    CHECK(g_kernelEntry64 >= WINDOW, "in the kernel window: a higher-half kernel");
    CHECK(g_kernelAddress >= 0x100000 && g_kernelEnd <= 0x40000000u, "between 1 MiB and 1 GiB");
    file = kept;
}

void elf_tests(const char *real_kernel)
{
    loads_a_good_64_bit_kernel();
    loads_an_identity_mapped_64_bit_kernel();
    loads_a_position_independent_64_bit_kernel();
    refuses_bad_64_bit_kernels();
    loads_and_refuses_32_bit_kernels();
    loads_a_kernel_past_the_old_3_mib_wall();
    refuses_a_segment_outside_usable_memory();
    moves_a_kernel_whose_place_is_taken();
    a_read_error_fails_the_load();
    usable_memory_follows_the_map();
    the_build_s_kernel(real_kernel);
}

/*
 * la57.h - five-level paging from the UEFI loader (TheTaaJ K205).
 *
 * With LA57 a PC walks five levels of page tables, 57-bit addresses.
 * TheTaaJBoot switches it on whenever the CPU has it (as Linux does);
 * the kernel reads CR4 and makes its own tables the same shape.
 *
 * The difficulty: CR4.LA57 can only change while paging is off, and
 * UEFI runs the loader in long mode, where paging is always on. So the
 * loader leaves long mode for a moment, as Linux's EFI stub does:
 *
 *   64-bit   a GDT of its own, then a far return to a 32-bit code
 *            segment: compatibility mode, still long mode, still paging
 *   32-bit   paging off (long mode becomes inactive: EFER.LME stays set),
 *            CR4.LA57 on, CR3 = the five-level root, paging on (long mode
 *            again, compatibility), a far return to the 64-bit segment
 *   64-bit   RDI = the boot info, jump to the kernel
 *
 * The code runs from a page below 4 GiB, identity-mapped by both the
 * old tables and the new: the 32-bit part can only reach the first
 * 4 GiB, and the instruction after each switch must be where it was.
 * The loader's own image and stack may be anywhere, so the trampoline
 * is copied to that page, with its own stack. Its addresses are filled
 * in there, as the kernel's trampoline for the other CPUs does.
 *
 * Everything is set up before ExitBootServices (memory comes from the
 * firmware); only the jump is after.
 */
#ifndef __LA57_H__
#define __LA57_H__

/* Whether the CPU has five-level paging: CPUID leaf 7, ECX bit 16.
 * Leaf 7 must be in the range leaf 0 reports. */
static int FiveLevelsSupported(void)
{
    uint32_t A = 0, B, C = 0, D;
    __asm__ volatile("cpuid" : "+a"(A), "=b"(B), "+c"(C), "=d"(D));
    if (A < 7) return 0;
    A = 7;
    C = 0;
    __asm__ volatile("cpuid" : "+a"(A), "=b"(B), "+c"(C), "=d"(D));
    return (C >> 16) & 1;
}

/* The trampoline: copied to its page and entered at its first byte in
 * 64-bit mode with RBX = the page. Position-independent: every address
 * is the page plus an offset, or one of the fields at its end, which
 * PrepareFiveLevels fills in. */
__asm__(
    ".section .text\n"
    ".globl taaj_la57_start\n"
    ".globl taaj_la57_gdt_base\n"
    ".globl taaj_la57_root\n"
    ".globl taaj_la57_entry\n"
    ".globl taaj_la57_info\n"
    ".globl taaj_la57_end\n"
    ".code64\n"
    "taaj_la57_start:\n"
    /* Its own stack: the loader's may be above 4 GiB, which the 32-bit
     * part cannot use. */
    "    leaq (taaj_la57_stack_top - taaj_la57_start)(%rbx), %rsp\n"
    /* No PCIDs: clearing CR0.PG with CR4.PCIDE set is a fault. */
    "    movq %cr4, %rax\n"
    "    andq $~(1 << 17), %rax\n"
    "    movq %rax, %cr4\n"
    "    lgdt (taaj_la57_gdtr - taaj_la57_start)(%rbx)\n"
    /* To 32-bit code: selector 0x10, at the page's compat label. */
    "    leaq (1f - taaj_la57_start)(%rbx), %rax\n"
    "    pushq $0x10\n"
    "    pushq %rax\n"
    "    lretq\n"
    ".code32\n"
    "1:\n"
    "    movw $0x18, %ax\n"
    "    movw %ax, %ds\n"
    "    movw %ax, %es\n"
    "    movw %ax, %ss\n"
    /* Paging off: long mode becomes inactive. */
    "    movl %cr0, %eax\n"
    "    andl $0x7fffffff, %eax\n"
    "    movl %eax, %cr0\n"
    /* PAE and LA57, and the five-level root. */
    "    movl %cr4, %eax\n"
    "    orl $((1 << 5) | (1 << 12)), %eax\n"
    "    movl %eax, %cr4\n"
    "    movl (taaj_la57_root - taaj_la57_start)(%ebx), %eax\n"
    "    movl %eax, %cr3\n"
    /* Paging on: EFER.LME is still set, so long mode again. */
    "    movl %cr0, %eax\n"
    "    orl $0x80000000, %eax\n"
    "    movl %eax, %cr0\n"
    /* To 64-bit code: selector 0x08. */
    "    leal (2f - taaj_la57_start)(%ebx), %eax\n"
    "    pushl $0x08\n"
    "    pushl %eax\n"
    "    lretl\n"
    ".code64\n"
    "2:\n"
    "    movl %ebx, %ebx\n"           /* RBX's top half is not promised */
    "    movq (taaj_la57_info - taaj_la57_start)(%rbx), %rdi\n"
    "    movq (taaj_la57_entry - taaj_la57_start)(%rbx), %rax\n"
    "    jmp *%rax\n"
    ".balign 8\n"
    /* null; 64-bit code (0x08); 32-bit code (0x10); data (0x18). */
    "taaj_la57_gdt:\n"
    "    .quad 0\n"
    "    .quad 0x00AF9A000000FFFF\n"
    "    .quad 0x00CF9A000000FFFF\n"
    "    .quad 0x00CF92000000FFFF\n"
    "taaj_la57_gdtr:\n"
    "    .word 31\n"
    "taaj_la57_gdt_base:\n"
    "    .quad 0\n"
    ".balign 8\n"
    "taaj_la57_root:  .quad 0\n"
    "taaj_la57_entry: .quad 0\n"
    "taaj_la57_info:  .quad 0\n"
    "    .space 256\n"
    "taaj_la57_stack_top:\n"
    "taaj_la57_end:\n");

extern const uint8_t taaj_la57_start[], taaj_la57_gdt_base[], taaj_la57_root[], taaj_la57_entry[],
    taaj_la57_info[], taaj_la57_end[];

/* Where the trampoline was copied (0: five levels not used). */
static uint64_t g_La57Page;

/* The offset of a trampoline field in its page. */
#define LA57_FIELD(Field) ((uintptr_t)(Field) - (uintptr_t)taaj_la57_start)

/* Before ExitBootServices: when the CPU has five levels, a fifth table
 * above `Root4` (its first and last entries both the PML4, as the BIOS
 * loader's), and the trampoline copied below 4 GiB. Returns the root to
 * enter the kernel with; `Root4` itself when five levels are not used,
 * or when there is no memory for them (said, and booted with four). */
static uint64_t PrepareFiveLevels(uint64_t Root4)
{
    if (!FiveLevelsSupported()) return Root4;
    UINTN Size = (UINTN)(taaj_la57_end - taaj_la57_start);
    EFI_PHYSICAL_ADDRESS Pages = FOUR_GIB - 1;
    if (Size > EFI_PAGE_SIZE || EFI_ERROR(BS->AllocatePages(AllocateMaxAddress, EfiLoaderData, 2, &Pages))) {
        Print(L"  five-level paging: no memory below 4 GiB for it - four levels\r\n");
        return Root4;
    }
    uint64_t *Pml5 = (uint64_t *)(uintptr_t)Pages;
    memset(Pml5, 0, EFI_PAGE_SIZE);
    Pml5[0] = Root4 | PAGE_PRESENT | PAGE_WRITABLE;
    Pml5[511] = Root4 | PAGE_PRESENT | PAGE_WRITABLE;

    uint64_t Page = Pages + EFI_PAGE_SIZE;
    memcpy((void *)(uintptr_t)Page, taaj_la57_start, Size);
    /* The GDT is the four quads just before the GDTR's limit word. */
    uint64_t GdtBase = Page + LA57_FIELD(taaj_la57_gdt_base) - 2 - 4 * 8;
    memcpy((void *)(uintptr_t)(Page + LA57_FIELD(taaj_la57_gdt_base)), &GdtBase, 8);
    uint64_t Root5 = Pages;
    memcpy((void *)(uintptr_t)(Page + LA57_FIELD(taaj_la57_root)), &Root5, 8);
    g_La57Page = Page;
    Print(L"  five-level paging (LA57)\r\n");
    return Root5;
}

/* After ExitBootServices: into the kernel through the trampoline, which
 * switches LA57 on with the five-level root PrepareFiveLevels made.
 * Only when it returned one (g_La57Page set). */
static void __attribute__((noreturn)) EnterKernelFiveLevels(uint64_t Entry, uint64_t Info)
{
    uint64_t Page = g_La57Page;
    memcpy((void *)(uintptr_t)(Page + LA57_FIELD(taaj_la57_entry)), &Entry, 8);
    memcpy((void *)(uintptr_t)(Page + LA57_FIELD(taaj_la57_info)), &Info, 8);
    __asm__ volatile(
        "cli\n\t"
        "mov %0, %%rbx\n\t"
        "jmp *%0\n\t"
        :
        : "r"(Page)
        : "rbx", "memory");
    __builtin_unreachable();
}

#endif

/* main.c - TheTaaJBoot for UEFI.
 *
 * The UEFI counterpart of stage1 + stage2: it loads the same kernel ELF
 * and hands it the same TaajBootInfo, so the kernel cannot tell which
 * firmware booted it.
 *
 * UEFI does much of what the BIOS loader does by hand. The CPU is
 * already in 64-bit mode with paging on; the firmware reads FAT itself;
 * graphics, ACPI and the memory map are a function call away. What is
 * left is:
 *
 *   1. read \kernel\kernel.elf from the partition this loader came from
 *   2. copy its segments to the physical addresses it was linked for
 *   3. collect the framebuffer and the ACPI RSDP
 *   4. build page tables with the mappings the protocol promises
 *   5. take the final memory map and exit boot services - after which
 *      the firmware is gone and the machine belongs to us
 *   6. translate the memory map, switch page tables, jump
 *
 * Step 5 is the delicate one: the memory map has a "key" that changes
 * whenever memory is allocated or freed, and ExitBootServices only
 * succeeds with the current key. So nothing may allocate - not even
 * printing, which can allocate inside the firmware - between reading the
 * map and exiting. */

#include <stdint.h>
#include <stddef.h>

#include "efi.h"
#include "common.h"
#include "elf64.h"
#include "relocate.h"
#include "taajboot.h"
#include "menu.h"
#include "ab.h"
#include "verify.h"
#include "crashvar.h"
#include "runtime.h"
#include "memkind.h"

#define KERNEL_PATH         L"\\kernel\\kernel.elf"
/* The boot info's room in the hand-off block: TaajBootInfo_t, padded.
 * A field added past it would overrun the name that follows. */
#define INFO_BYTES          256
_Static_assert(INFO_BYTES >= sizeof(TaajBootInfo_t), "the hand-off block's room for the boot info is smaller than TaajBootInfo_t");
#define LOADER_NAME         "TheTaaJBoot"   /* the kernel adds "(UEFI)" from BootMethod */

/* The protocol's kernel window: virtual KERNEL_WINDOW + x -> physical x,
 * for x below 1 GiB. The kernel is linked to run there. */
#define KERNEL_WINDOW       0xFFFFFFFF80000000ULL
#define KERNEL_WINDOW_SIZE  0x40000000ULL

#define TWO_MIB             0x200000ULL
#define ONE_GIB             0x40000000ULL
#define FOUR_GIB            0x100000000ULL

#define PAGE_PRESENT        0x001ULL
#define PAGE_WRITABLE       0x002ULL
#define PAGE_HUGE           0x080ULL

/* Five-level paging when the CPU has it (K205): uses the constants above. */
#include "la57.h"

/* ---- loading the kernel ------------------------------------------------ */

/* How far up from its linked place the kernel was put (K135): a whole
 * number of the window's 2 MiB pages, which the window then maps it at
 * (BuildPageTables). The kernel reads it from the boot info. */
static uint64_t g_Moved;

/* How many of the kernel's relocations were applied (K135): a kernel
 * linked position-independent has one for each address it holds as
 * data. The virtual move they are applied for is 0 until the kernel can
 * run elsewhere than where it is linked (K135's kernel step); applying
 * them for 0 checks each word holds its linked address, every boot. */
static uint64_t g_Relocated;

/* How far up the kernel's virtual addresses are moved from where they
 * are linked (K135): a whole number of 2 MiB pages, the image staying in
 * the window's gigabyte. Random on every boot (K135's last step,
 * k135-kaslr-3) unless the command line says "noslide" - for debugging
 * at the linked addresses; "slide=random", from before it was the
 * default, still means the same;
 * the relocations are applied for it, the window mapped for it, the
 * entry moved by it, and the boot info's KernelVirtual tells the kernel. */
static uint64_t g_Slide;


/* The firmware's random bytes (boot-rng-1, EFI_RNG_PROTOCOL), taken
 * once before the kernel is placed: two words for its place, mixed into
 * Entropy(), and 32 bytes for the kernel's own generator, handed on in
 * the boot info (RngSeed) - apart, so that the place, which a program
 * may come to guess from the kernel's addresses, tells nothing of the
 * generator's seed. Zeroed here once handed on (Forget). */
static uint64_t g_PlaceSeed[2];
static unsigned g_PlaceSeedUsed;
static int g_HavePlaceSeed;
static uint8_t g_KernelSeed[32];
static int g_HaveKernelSeed;

static void TakeFirmwareRandom(void)
{
    g_HavePlaceSeed = FirmwareRandom((uint8_t *)g_PlaceSeed, sizeof g_PlaceSeed);
    g_HaveKernelSeed = FirmwareRandom(g_KernelSeed, sizeof g_KernelSeed);
    Print(g_HaveKernelSeed ? L"  random bytes from the firmware: yes\r\n"
                           : L"  random bytes from the firmware: none (no EFI_RNG_PROTOCOL)\r\n");
}

/* A random number for the kernel's place: RDRAND where the CPU has it
 * (CPUID 1, ECX bit 30), the time-stamp counter mixed in always, and the
 * firmware's random words when it gave some (boot-rng-1). Not a secret
 * anyone could not guess with patience - a place that differs from boot
 * to boot, which is what K135's "random" asks. */
static uint64_t Entropy(void)
{
    uint32_t Low, High, A = 1, B, C = 0, D;
    __asm__ volatile("rdtsc" : "=a"(Low), "=d"(High));
    uint64_t X = ((uint64_t)High << 32) | Low;
    __asm__ volatile("cpuid" : "+a"(A), "=b"(B), "+c"(C), "=d"(D));
    if (C & (1u << 30)) {
        for (int i = 0; i < 10; i++) {
            uint64_t R;
            unsigned char Ok;
            __asm__ volatile("rdrand %0; setc %1" : "=r"(R), "=qm"(Ok));
            if (Ok) { X ^= R; break; }
        }
    }
    if (g_HavePlaceSeed) X ^= g_PlaceSeed[g_PlaceSeedUsed++ % 2];
    /* splitmix64's finish: every bit of X moves every bit of the answer. */
    X += 0x9E3779B97F4A7C15ULL;
    X = (X ^ (X >> 30)) * 0xBF58476D1CE4E5B9ULL;
    X = (X ^ (X >> 27)) * 0x94D049BB133111EBULL;
    return X ^ (X >> 31);
}

/* Copies the kernel's segments to their physical addresses - the same
 * checks the BIOS loader's load_elf64 makes - moved up by g_Moved
 * (K135): to the first place up from where it is linked that the
 * firmware has free (the linked place itself, mostly), or with RANDOM
 * to a random one of them. With SLIDE, its virtual addresses are moved
 * too, to a random place in the window (g_Slide). */
static EFI_STATUS LoadKernel(const uint8_t *File, UINTN FileSize,
                             TaajBootInfo_t *Info, uint64_t *Entry, int Random, int Slide)
{
    const Elf64_Ehdr *Header = (const Elf64_Ehdr *)File;

    if (FileSize < sizeof(Elf64_Ehdr)
        || *(const uint32_t *)Header->e_ident != ELF_MAGIC
        || Header->e_ident[4] != ELF_CLASS_64
        || Header->e_ident[5] != ELF_DATA_LSB
        || (Header->e_type != ELF_TYPE_EXEC && Header->e_type != ELF_TYPE_DYN)
        || Header->e_machine != ELF_MACHINE_X86_64
        || Header->e_phentsize != sizeof(Elf64_Phdr)
        || Header->e_phoff + (uint64_t)Header->e_phnum * sizeof(Elf64_Phdr) > FileSize) {
        Print(L"TheTaaJBoot: kernel.elf is not an x86_64 ELF64 executable\r\n");
        return EFI_LOAD_ERROR;
    }

    const Elf64_Phdr *Segments = (const Elf64_Phdr *)(File + Header->e_phoff);
    uint64_t Low = ~0ULL, High = 0;

    /* First pass: check every segment, and find the span they cover. */
    for (uint16_t i = 0; i < Header->e_phnum; i++) {
        const Elf64_Phdr *S = &Segments[i];
        if (S->p_type != PT_LOAD || S->p_memsz == 0) continue;
        if (S->p_vaddr != KERNEL_WINDOW + S->p_paddr
            || S->p_paddr + S->p_memsz > KERNEL_WINDOW_SIZE
            || S->p_filesz > S->p_memsz
            || S->p_offset + S->p_filesz > FileSize) {
            Print(L"TheTaaJBoot: a kernel segment is outside the kernel window\r\n");
            return EFI_LOAD_ERROR;
        }
        if (S->p_paddr < Low) Low = S->p_paddr;
        if (S->p_paddr + S->p_memsz > High) High = S->p_paddr + S->p_memsz;
    }
    if (High == 0) {
        Print(L"TheTaaJBoot: the kernel has nothing to load\r\n");
        return EFI_LOAD_ERROR;
    }

    /* Claim the physical pages. On the BIOS path the loader simply
     * writes at the linked place; here the firmware owns memory and must
     * be asked, and refuses where something of its own is already. So
     * each place a whole number of 2 MiB up (the window's pages) is
     * asked for in turn, inside the window's gigabyte (K135): from the
     * linked place up, or from a random one round. Before K135 a
     * firmware with anything at 1 MiB could not boot TheTaaJ. */
    uint64_t Base = Low & ~(uint64_t)(EFI_PAGE_SIZE - 1);
    UINTN Pages = (High - Base + EFI_PAGE_SIZE - 1) / EFI_PAGE_SIZE;
    uint64_t Places = (KERNEL_WINDOW_SIZE - High) / TWO_MIB + 1;
    /* RANDOM: one of the places that are moved, 1 to Places - 1, from a
     * random one round - and the linked place only if none of them is
     * free. Round from a random one among all of them, as first written,
     * a pick inside what the firmware keeps for itself (the top of the
     * first GiB, on a machine with 1 GiB) went up to the end, round to 0,
     * and took the linked place: "place=random, but the kernel says it
     * was not moved", one boot in a few dozen (TheTaaJ uefi-place-random). */
    uint64_t Others = Places - 1;
    uint64_t First = (Random && Others > 0) ? Entropy() % Others : 0;
    EFI_STATUS Status = EFI_NOT_FOUND;
    for (uint64_t n = 0; n < Places; n++) {
        uint64_t Moved = (Random && Others > 0)
            ? (n < Others ? 1 + (First + n) % Others : 0) * TWO_MIB
            : n * TWO_MIB;
        EFI_PHYSICAL_ADDRESS Address = Base + Moved;
        Status = BS->AllocatePages(AllocateAddress, EfiLoaderData, Pages, &Address);
        if (!EFI_ERROR(Status)) {
            g_Moved = Moved;
            break;
        }
    }
    if (EFI_ERROR(Status)) {
        Print(L"TheTaaJBoot: no room for the kernel in the first GiB, at ");
        PrintHex(Base);
        Print(L" or any 2 MiB step up\r\n");
        return Status;
    }

    /* Second pass: copy, and zero what the file does not hold (.bss). */
    for (uint16_t i = 0; i < Header->e_phnum; i++) {
        const Elf64_Phdr *S = &Segments[i];
        if (S->p_type != PT_LOAD || S->p_memsz == 0) continue;
        uint8_t *Target = (uint8_t *)(uintptr_t)(S->p_paddr + g_Moved);
        memcpy(Target, File + S->p_offset, S->p_filesz);
        memset(Target + S->p_filesz, 0, S->p_memsz - S->p_filesz);
    }

    /* SLIDE: one of the 2 MiB steps up that keep all of the image in the
     * window's gigabyte (High + g_Slide at most KERNEL_WINDOW_SIZE), never
     * 0 - a kernel that cannot be relocated (ET_EXEC) is not moved. */
    uint64_t Slides = (KERNEL_WINDOW_SIZE - High) / TWO_MIB;
    if (Slide && Header->e_type == ELF_TYPE_DYN && Slides > 0)
        g_Slide = (1 + Entropy() % Slides) * TWO_MIB;

    /* Its relocations (K135), in the copy - where its bytes are now, at
     * Low + g_Moved physical, linked at KERNEL_WINDOW + Low - for the
     * slide: refused before any word is written. */
    const char *Why = RelocateKernel((uint8_t *)(uintptr_t)(Low + g_Moved), KERNEL_WINDOW + Low,
                                     High - Low, Segments, Header->e_phnum, g_Slide, &g_Relocated);
    if (Why) {
        Print(L"TheTaaJBoot: the kernel's relocations: ");
        PrintAscii(Why);
        Print(L"\r\n");
        return EFI_LOAD_ERROR;
    }

    Info->KernelPhysical = Low + g_Moved;
    Info->KernelVirtual  = KERNEL_WINDOW + Low + g_Slide;
    Info->KernelSize     = High - Low;
    *Entry = Header->e_entry + g_Slide;
    return EFI_SUCCESS;
}

/* ---- framebuffer and ACPI ------------------------------------------------- */

/* The position and width of the run of 1 bits in a colour mask. */
static void MaskToField(uint32_t Mask, uint8_t *Size, uint8_t *Shift)
{
    uint8_t s = 0, n = 0;
    if (Mask) {
        while (!(Mask & 1)) { Mask >>= 1; s++; }
        while (Mask & 1)    { Mask >>= 1; n++; }
    }
    *Shift = s;
    *Size = n;
}

/* The screen's native resolution from its EDID (TheTaaJ K39): the first
 * detailed timing, at byte 54 - its pixel clock (54-55; 0 if it is not
 * a timing), active width (56, and the high four bits of 58) and height
 * (59, and the high four of 61). 0 if there is none. */
static int EdidNative(const uint8_t *Edid, uint32_t Size, uint32_t *Width, uint32_t *Height)
{
    static const uint8_t Header[8] = { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 };
    if (!Edid || Size < 128) {
        return 0;
    }
    for (int i = 0; i < 8; i++) {
        if (Edid[i] != Header[i]) {
            return 0;
        }
    }
    if (Edid[54] == 0 && Edid[55] == 0) {
        return 0;
    }
    *Width = Edid[56] | ((uint32_t)(Edid[58] & 0xF0) << 4);
    *Height = Edid[59] | ((uint32_t)(Edid[61] & 0xF0) << 4);
    return *Width && *Height;
}

/* The biggest screen chosen when the EDID's own size has no mode
 * (ui-polish-1): the desktop scales itself past 2560x1440 (K124). And
 * with no EDID, when the firmware's own mode is smaller than the least
 * the desktop is laid out for: the biggest up to 1920x1080. */
#define CAP_WIDTH 2560
#define CAP_HEIGHT 1600
#define NO_EDID_WIDTH 1920
#define NO_EDID_HEIGHT 1080
#define LEAST_WIDTH 1024
#define LEAST_HEIGHT 768

/* The firmware's mode is often its own choice (OVMF: 1280x800), not the
 * screen's. If the screen says its size, and a mode with a framebuffer
 * has exactly that size, change to it: a flat panel shown at any other
 * size is blurred by its own scaler, and TheTaaJ scales a screen of
 * many pixels itself, sharp (K124). If no mode has it (ui-polish-1),
 * the biggest no bigger than it either way (and CAP_WIDTH x
 * CAP_HEIGHT), if that is bigger than the firmware's. With no EDID the
 * firmware's mode stays - a VM's firmware sizes it to its window - unless
 * it is smaller than LEAST_WIDTH x LEAST_HEIGHT: then the biggest up to
 * NO_EDID_WIDTH x NO_EDID_HEIGHT. */
static void ChooseNativeMode(EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop)
{
    EFI_GUID Active = EFI_EDID_ACTIVE_PROTOCOL_GUID;
    EFI_GUID Discovered = EFI_EDID_DISCOVERED_PROTOCOL_GUID;
    EFI_EDID_PROTOCOL *Edid = NULL;
    uint32_t Width = 0, Height = 0;
    int Known;

    Known = !EFI_ERROR(BS->LocateProtocol(&Active, NULL, (void **)&Edid))
        || !EFI_ERROR(BS->LocateProtocol(&Discovered, NULL, (void **)&Edid));
    Known = Known && EdidNative(Edid->Edid, Edid->SizeOfEdid, &Width, &Height);
    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *Now = Gop->Mode->Info;
    uint32_t NowWidth = Now->HorizontalResolution, NowHeight = Now->VerticalResolution;
    if (Known && NowWidth == Width && NowHeight == Height) {
        return;
    }
    if (!Known && NowWidth >= LEAST_WIDTH && NowHeight >= LEAST_HEIGHT) {
        return;
    }
    uint32_t MostWidth = Known ? (Width < CAP_WIDTH ? Width : CAP_WIDTH) : NO_EDID_WIDTH;
    uint32_t MostHeight = Known ? (Height < CAP_HEIGHT ? Height : CAP_HEIGHT) : NO_EDID_HEIGHT;
    uint32_t Best = Gop->Mode->MaxMode, BestWidth = 0, BestHeight = 0;
    uint64_t BestArea = (uint64_t)NowWidth * NowHeight;
    for (uint32_t Number = 0; Number < Gop->Mode->MaxMode; Number++) {
        EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *Info;
        UINTN Size;
        if (EFI_ERROR(Gop->QueryMode(Gop, Number, &Size, &Info)) || Info->PixelFormat == PixelBltOnly) {
            continue;
        }
        uint32_t W = Info->HorizontalResolution, H = Info->VerticalResolution;
        if (Known && W == Width && H == Height) {
            if (!EFI_ERROR(Gop->SetMode(Gop, Number))) {
                Print(L"TheTaaJ: the screen's own size, ");
                PrintDecimal(Width);
                Print(L"x");
                PrintDecimal(Height);
                Print(L"\r\n");
            }
            return;
        }
        if (W <= MostWidth && H <= MostHeight && (uint64_t)W * H > BestArea) {
            Best = Number;
            BestWidth = W;
            BestHeight = H;
            BestArea = (uint64_t)W * H;
        }
    }
    if (Best < Gop->Mode->MaxMode && !EFI_ERROR(Gop->SetMode(Gop, Best))) {
        Print(L"TheTaaJ: the biggest screen that fits, ");
        PrintDecimal(BestWidth);
        Print(L"x");
        PrintDecimal(BestHeight);
        Print(L"\r\n");
    }
}

static void FindFramebuffer(TaajFramebuffer_t *Fb)
{
    EFI_GUID GopGuid = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;
    EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop;

    if (EFI_ERROR(BS->LocateProtocol(&GopGuid, NULL, (void **)&Gop)) || !Gop->Mode) {
        return;  /* no graphics: Address stays 0 */
    }
    ChooseNativeMode(Gop);
    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *Mode = Gop->Mode->Info;

    switch (Mode->PixelFormat) {
    case PixelRedGreenBlueReserved8BitPerColor:  /* bytes R, G, B, x */
        Fb->RedSize = Fb->GreenSize = Fb->BlueSize = 8;
        Fb->RedShift = 0; Fb->GreenShift = 8; Fb->BlueShift = 16;
        break;
    case PixelBlueGreenRedReserved8BitPerColor:  /* bytes B, G, R, x */
        Fb->RedSize = Fb->GreenSize = Fb->BlueSize = 8;
        Fb->RedShift = 16; Fb->GreenShift = 8; Fb->BlueShift = 0;
        break;
    case PixelBitMask:
        MaskToField(Mode->PixelInformation.RedMask,   &Fb->RedSize,   &Fb->RedShift);
        MaskToField(Mode->PixelInformation.GreenMask, &Fb->GreenSize, &Fb->GreenShift);
        MaskToField(Mode->PixelInformation.BlueMask,  &Fb->BlueSize,  &Fb->BlueShift);
        break;
    default:
        return;  /* PixelBltOnly: drawing only through firmware calls */
    }

    /* Every GOP linear format is 4 bytes per pixel. */
    Fb->Address = Gop->Mode->FrameBufferBase;
    Fb->Width   = Mode->HorizontalResolution;
    Fb->Height  = Mode->VerticalResolution;
    Fb->Pitch   = Mode->PixelsPerScanLine * 4;
    Fb->Bpp     = 32;
}

static uint64_t FindAcpi(void)
{
    EFI_GUID Acpi20 = EFI_ACPI_20_TABLE_GUID;
    EFI_GUID Acpi10 = EFI_ACPI_10_TABLE_GUID;
    uint64_t Found = 0;

    for (UINTN i = 0; i < ST->NumberOfTableEntries; i++) {
        EFI_CONFIGURATION_TABLE *Table = &ST->ConfigurationTable[i];
        if (GuidEqual(&Table->VendorGuid, &Acpi20)) {
            return (uint64_t)(uintptr_t)Table->VendorTable;
        }
        if (GuidEqual(&Table->VendorGuid, &Acpi10)) {
            Found = (uint64_t)(uintptr_t)Table->VendorTable;
        }
    }
    return Found;
}

/* SMBIOS's entry point (TheTaaJ K227): what the firmware says the
 * machine is. Version 3's (a 64-bit table address) if the firmware has
 * both. 0 if neither: the kernel then looks where a BIOS leaves one. */
static uint64_t FindSmbios(void)
{
    EFI_GUID Smbios3 = { 0xf2fd1544, 0x9794, 0x4a2c, { 0x99, 0x2e, 0xe5, 0xbb, 0xcf, 0x20, 0xe3, 0x94 } };
    EFI_GUID Smbios  = { 0xeb9d2d31, 0x2d88, 0x11d3, { 0x9a, 0x16, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x4d } };
    uint64_t Found = 0;

    for (UINTN i = 0; i < ST->NumberOfTableEntries; i++) {
        EFI_CONFIGURATION_TABLE *Table = &ST->ConfigurationTable[i];
        if (GuidEqual(&Table->VendorGuid, &Smbios3)) {
            return (uint64_t)(uintptr_t)Table->VendorTable;
        }
        if (GuidEqual(&Table->VendorGuid, &Smbios)) {
            Found = (uint64_t)(uintptr_t)Table->VendorTable;
        }
    }
    return Found;
}

/* ---- page tables ---------------------------------------------------------- */

/* Like the BIOS loader's tables, all 2 MiB pages:
 *
 *   identity       0 .. Gigabytes GiB -> the same physical addresses
 *   kernel window  KERNEL_WINDOW + g_Slide + x -> x + g_Moved, up to the
 *                  window's gigabyte (where LoadKernel put the kernel's
 *                  bytes, and the virtual addresses it moved it to, K135;
 *                  below g_Slide, nothing)
 *
 * The protocol promises the first 4 GiB identity-mapped. On UEFI, RAM
 * above 4 GiB may hold things the jump still needs - this loader's own
 * code and stack - so the identity map covers all of RAM, at least 4 GiB.
 *
 * Layout of the allocation, one 4 KiB table each:
 *   [0] PML4  [1] identity PDPT  [2] window PDPT  [3] window PD
 *   [4 ..]    one identity PD per GiB */
static EFI_STATUS BuildPageTables(uint64_t Gigabytes, uint64_t *Root)
{
    UINTN Pages = 4 + Gigabytes;
    EFI_PHYSICAL_ADDRESS Address = FOUR_GIB - 1;  /* anywhere below 4 GiB */
    EFI_STATUS Status = BS->AllocatePages(AllocateMaxAddress, EfiLoaderData, Pages, &Address);
    if (EFI_ERROR(Status)) return Status;

    uint64_t *Tables = (uint64_t *)(uintptr_t)Address;
    memset(Tables, 0, Pages * EFI_PAGE_SIZE);

    uint64_t *Pml4 = Tables;
    uint64_t *IdentityPdpt = Tables + 512;
    uint64_t *WindowPdpt = Tables + 2 * 512;
    uint64_t *WindowPd = Tables + 3 * 512;
    const uint64_t Table = PAGE_PRESENT | PAGE_WRITABLE;
    const uint64_t Huge  = PAGE_PRESENT | PAGE_WRITABLE | PAGE_HUGE;

    Pml4[0] = (uint64_t)(uintptr_t)IdentityPdpt | Table;
    for (uint64_t g = 0; g < Gigabytes; g++) {
        uint64_t *Pd = Tables + (4 + g) * 512;
        IdentityPdpt[g] = (uint64_t)(uintptr_t)Pd | Table;
        for (uint64_t j = 0; j < 512; j++) {
            Pd[j] = (g * ONE_GIB + j * TWO_MIB) | Huge;
        }
    }

    Pml4[511] = (uint64_t)(uintptr_t)WindowPdpt | Table;
    WindowPdpt[510] = (uint64_t)(uintptr_t)WindowPd | Table;
    for (uint64_t j = g_Slide / TWO_MIB; j < 512; j++) {
        WindowPd[j] = (j * TWO_MIB - g_Slide + g_Moved) | Huge;
    }

    *Root = Address;
    return EFI_SUCCESS;
}

/* ---- the memory map -------------------------------------------------------- */

/* TranslateType: memkind.h. */

/* Converts the firmware's map into the protocol's: translated, sorted by
 * address, and with touching regions of the same type merged (a UEFI map
 * is often a hundred small pieces). Runs after ExitBootServices, so it
 * only computes - no firmware calls. Returns the number of regions. */
/* The memory the runtime services use (K224): every descriptor the
 * firmware marks EFI_MEMORY_RUNTIME, with what it is - for a kernel that
 * calls SetVariable, which must map it where it is (this loader does not
 * call SetVirtualAddressMap: the firmware keeps its physical addresses).
 * At most Max; returns how many. */
static uint32_t RuntimeRegions(const uint8_t *Map, UINTN MapSize, UINTN DescriptorSize,
                               TaajMemoryRegion_t *Out, uint32_t Max, int *Cut)
{
    uint32_t Count = 0;
    for (UINTN Offset = 0; Offset + DescriptorSize <= MapSize; Offset += DescriptorSize) {
        const EFI_MEMORY_DESCRIPTOR *D = (const EFI_MEMORY_DESCRIPTOR *)(Map + Offset);
        if (!(D->Attribute & EFI_MEMORY_RUNTIME)) continue;
        if (Count == Max) {
            /* More than kept: the kernel is told (platform-dev-1). */
            if (Cut) *Cut = 1;
            break;
        }
        uint32_t Kind = RuntimeKind(D->Type);
        Out[Count].Base = D->PhysicalStart;
        Out[Count].Length = D->NumberOfPages * EFI_PAGE_SIZE;
        Out[Count].Type = Kind;
        Out[Count].Reserved = 0;
        Count++;
    }
    return Count;
}

static uint32_t TranslateMemoryMap(const uint8_t *Map, UINTN MapSize, UINTN DescriptorSize,
                                   TaajMemoryRegion_t *Out)
{
    uint32_t Count = 0;

    for (UINTN Offset = 0; Offset + DescriptorSize <= MapSize; Offset += DescriptorSize) {
        const EFI_MEMORY_DESCRIPTOR *D = (const EFI_MEMORY_DESCRIPTOR *)(Map + Offset);
        TaajMemoryRegion_t Region = {
            .Base = D->PhysicalStart,
            .Length = D->NumberOfPages * EFI_PAGE_SIZE,
            .Type = TranslateType(D->Type, D->Attribute),
        };
        /* Insertion sort: the map is nearly always sorted already, which
         * makes this almost linear. */
        uint32_t i = Count++;
        while (i > 0 && Out[i - 1].Base > Region.Base) {
            Out[i] = Out[i - 1];
            i--;
        }
        Out[i] = Region;
    }

    uint32_t Merged = 0;
    for (uint32_t i = 0; i < Count; i++) {
        TaajMemoryRegion_t *Last = Merged ? &Out[Merged - 1] : NULL;
        if (Last && Last->Type == Out[i].Type && Last->Base + Last->Length == Out[i].Base) {
            Last->Length += Out[i].Length;
        } else {
            Out[Merged++] = Out[i];
        }
    }
    return Merged;
}

/* ---- the jump ------------------------------------------------------------- */

/* Switches to the loader's page tables and enters the kernel, with the
 * machine state the protocol describes. Interrupts off first: the
 * firmware's interrupt handlers no longer exist. The loader's own code
 * and stack stay reachable across the CR3 load because the new tables
 * identity-map all of RAM. */
static void __attribute__((noreturn)) EnterKernel(uint64_t Root, uint64_t Entry, uint64_t Info)
{
    __asm__ volatile(
        "cli\n\t"
        "mov %0, %%cr3\n\t"
        "mov %2, %%rdi\n\t"
        "jmp *%1\n\t"
        :
        : "r"(Root), "r"(Entry), "r"(Info)
        : "rdi", "memory");
    __builtin_unreachable();
}

/* ---- the entry point ---------------------------------------------------- */

/* The disk this loader came from, as written on it (TheTaaJ K78):
 * common.h's BootDiskOfImage, into the TaajBoot info. */
static void FindBootDisk(TaajBootInfo_t *Info)
{
    uint32_t Length;
    Info->BootDiskKind = BootDiskOfImage(Info->BootDiskId, &Length);
    Info->BootDiskLength = Length;
    /* Its TaajFS volume's id too (usb-volid-1). */
    if (VolumeIdOfImage(Info->BootVolumeId)) Info->BootVolumeIdLength = 16;
}

EFI_STATUS EFIAPI efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable)
{
    EFI_STATUS Status;

    ST = SystemTable;
    BS = SystemTable->BootServices;
    Image = ImageHandle;

    /* The firmware reboots the machine if a boot application runs for
     * five minutes. This one will run forever - as the OS. */
    BS->SetWatchdogTimer(0, 0, 0, NULL);

    Print(L"\r\nTheTaaJBoot (UEFI)\r\n");

    /* 0: which kernel, with what command line - the menu's, if the ESP
     * has one (K133); else the one kernel, with none. The default kernel
     * is A/B's choice (K132, ab.h) if the ESP has a boot.state. */
    static MenuEntry Entries[MENU_ENTRIES];
    AbState Ab;
    int HaveAb = 0;
    void *StateText;
    UINTN StateSize;
    if (!EFI_ERROR(ReadFile(AB_STATE_PATH, &StateText, &StateSize))) {
        HaveAb = AbParse((const char *)StateText, StateSize, &Ab);
        BS->FreePool(StateText);
        if (!HaveAb) Print(L"  \\kernel\\boot.state is not one this loader reads: booting \\kernel\\kernel.elf\r\n");
    }
    char Slot = HaveAb ? (Ab.Try != '-' && Ab.Left > 0 ? Ab.Try : Ab.Good) : 0;
    const CHAR16 *DefaultPath = HaveAb ? AbPath(Slot) : KERNEL_PATH;

    const CHAR16 *KernelPath = DefaultPath;
    const char *CommandLine = "";
    int Default = 1;
    void *Menu;
    UINTN MenuSize;
    if (!EFI_ERROR(ReadFile(MENU_PATH, &Menu, &MenuSize))) {
        int Timeout = 3, Columns = 0;
        int Count = MenuParse((const char *)Menu, MenuSize, Entries, &Timeout, &Columns);
        BS->FreePool(Menu);
        if (Count > 0) {
            int Chosen = MenuChoose(Entries, Count, Timeout, Columns);
            const CHAR16 *Path = Entries[Chosen].Path;
            const CHAR16 *Word = L"default";
            UINTN N = 0;
            while (Path[N] && Path[N] == Word[N]) N++;
            Default = Path[N] == 0 && Word[N] == 0;
            KernelPath = Default ? DefaultPath : Path;
            CommandLine = Entries[Chosen].CommandLine;
            Print(L"  booting ");
            PrintAscii(Entries[Chosen].Name);
            Print(L"\r\n");
        }
    }

    /* A/B (K132): only when the default kernel boots does the state
     * move on - a kernel chosen by its file name is not a try. */
    static char WithSlot[sizeof Entries[0].CommandLine];
    if (HaveAb && Default) {
        char Text[AB_STATE_SIZE];
        if (Ab.Try != '-' && Ab.Left > 0) {
            /* A try taken off before the kernel runs: one that hangs or
             * resets the machine is not tried again and again. If that
             * cannot be written, the try is not made at all. */
            AbState Next = Ab;
            Next.Left--;
            AbFormat(&Next, Text);
            if (EFI_ERROR(WriteFileStart(AB_STATE_PATH, Text, sizeof Text))) {
                Print(L"  cannot write boot.state: not trying the new kernel\r\n");
                Slot = Ab.Good;
                KernelPath = AbPath(Slot);
            } else {
                Print(L"  trying kernel ");
                CHAR16 Name[] = { (CHAR16)(Slot - 'a' + 'A'), 0 };
                Print(Name);
                Print(L" (it boots this once unless marked good)\r\n");
            }
        } else if (Ab.Try != '-') {
            /* Tried, and never marked good: back to the good one. */
            CHAR16 Tried[] = { (CHAR16)(Ab.Try - 'a' + 'A'), 0 };
            CHAR16 Good[] = { (CHAR16)(Ab.Good - 'a' + 'A'), 0 };
            Print(L"  kernel ");
            Print(Tried);
            Print(L" was tried and not marked good: booting kernel ");
            Print(Good);
            Print(L"\r\n");
            AbState Next = Ab;
            Next.Try = '-';
            Next.Left = 0;
            AbFormat(&Next, Text);
            if (EFI_ERROR(WriteFileStart(AB_STATE_PATH, Text, sizeof Text)))
                Print(L"  cannot write boot.state\r\n");
        }
        /* "slot=a" or "slot=b" after the entry's own command line. */
        UINTN N = 0;
        while (CommandLine[N] && N + 8 < sizeof WithSlot) { WithSlot[N] = CommandLine[N]; N++; }
        if (N > 0) WithSlot[N++] = ' ';
        const char *Word = "slot=";
        for (UINTN K = 0; Word[K]; K++) WithSlot[N++] = Word[K];
        WithSlot[N++] = Slot;
        WithSlot[N] = 0;
        CommandLine = WithSlot;
    }

    /* 1-2: the kernel. */
    void *File;
    UINTN FileSize;
    Status = ReadFile(KernelPath, &File, &FileSize);
    if (EFI_ERROR(Status)) {
        Print(L"cannot read ");
        Print(KernelPath);
        FAIL(L"", Status);
    }

    /* Its signature (K107, verify.h): with Secure Boot on, only a kernel
     * signed by the build's key boots. A new kernel being tried (A/B,
     * K132) that is not gives way to the good one, as one that did not
     * come up would - the machine still starts; a kernel chosen by name,
     * or the good one, that is not: nothing boots. */
    int Secure = SecureBootOn();
    Print(Secure ? L"  Secure Boot: on\r\n" : L"  Secure Boot: off\r\n");
    if (!KernelAllowed(KernelPath, File, FileSize, Secure)) {
        BS->FreePool(File);
        if (!(HaveAb && Default && Slot != Ab.Good))
            FAIL(L"the kernel is not signed by this loader's key", EFI_SECURITY_VIOLATION);
        CHAR16 Good[] = { (CHAR16)(Ab.Good - 'a' + 'A'), 0 };
        Print(L"  booting kernel ");
        Print(Good);
        Print(L", the good one, instead\r\n");
        /* The try is over: written as one that never came up. */
        char Text[AB_STATE_SIZE];
        AbState Next = Ab;
        Next.Try = '-';
        Next.Left = 0;
        AbFormat(&Next, Text);
        if (EFI_ERROR(WriteFileStart(AB_STATE_PATH, Text, sizeof Text)))
            Print(L"  cannot write boot.state\r\n");
        Slot = Ab.Good;
        KernelPath = AbPath(Slot);
        /* "slot=" is the command line's last word: its letter last. */
        UINTN End = 0;
        while (WithSlot[End]) End++;
        if (End > 0) WithSlot[End - 1] = Slot;
        Status = ReadFile(KernelPath, &File, &FileSize);
        if (EFI_ERROR(Status)) {
            Print(L"cannot read ");
            Print(KernelPath);
            FAIL(L"", Status);
        }
        if (!KernelAllowed(KernelPath, File, FileSize, Secure))
            FAIL(L"the kernel is not signed by this loader's key", EFI_SECURITY_VIOLATION);
    }
    /* Measured (K107, verify.h): PCR 9 says which kernel ran. */
    MeasureKernel(File, FileSize);

    /* The last boot's crash (K224, crashvar.h): taken from its variable
     * now, while the runtime services are still the boot's; handed on in
     * the boot info below. */
    uint32_t CrashSize = CrashTake();
    if (LineHas(CommandLine, "crashrec=plant")) CrashPlant();

    /* The firmware's random bytes (boot-rng-1): before the kernel is
     * placed, which uses them. */
    TakeFirmwareRandom();

    /* The handoff block: boot info, loader name and both memory maps, in
     * one allocation below 4 GiB (the kernel reads it through the
     * identity map). Sized from the current map, plus room for the
     * entries the allocations themselves add. */
    UINTN MapSize = 0, MapKey, DescriptorSize;
    uint32_t DescriptorVersion;
    BS->GetMemoryMap(&MapSize, NULL, &MapKey, &DescriptorSize, &DescriptorVersion);
    UINTN MapCapacity = MapSize + 16 * DescriptorSize;
    UINTN RegionCapacity = MapCapacity / DescriptorSize;

    const UINTN InfoBytes = INFO_BYTES;
    const UINTN NameBytes = 64;
    const UINTN LineBytes = sizeof Entries[0].CommandLine;
    const UINTN CrashBytes = (CRASH_RECORD_MAX + 7) & ~(UINTN)7;  /* the regions after it stay 8-byte aligned */
    const UINTN SeedBytes = sizeof g_KernelSeed;  /* 32: the regions after it stay 8-byte aligned */
    const UINTN RuntimeBytes = RUNTIME_REGIONS_MAX * sizeof(TaajMemoryRegion_t);
    UINTN HandoffBytes = InfoBytes + NameBytes + LineBytes + CrashBytes + SeedBytes + RuntimeBytes + RegionCapacity * sizeof(TaajMemoryRegion_t) + MapCapacity;
    UINTN HandoffPages = (HandoffBytes + EFI_PAGE_SIZE - 1) / EFI_PAGE_SIZE;
    EFI_PHYSICAL_ADDRESS Handoff = FOUR_GIB - 1;
    Status = BS->AllocatePages(AllocateMaxAddress, EfiLoaderData, HandoffPages, &Handoff);
    if (EFI_ERROR(Status)) FAIL(L"no memory for the boot info", Status);
    memset((void *)(uintptr_t)Handoff, 0, HandoffPages * EFI_PAGE_SIZE);

    TaajBootInfo_t *Info = (TaajBootInfo_t *)(uintptr_t)Handoff;
    char *Name = (char *)(uintptr_t)(Handoff + InfoBytes);
    char *Line = (char *)(uintptr_t)(Handoff + InfoBytes + NameBytes);
    uint8_t *Crash = (uint8_t *)(uintptr_t)(Handoff + InfoBytes + NameBytes + LineBytes);
    uint8_t *Seed = (uint8_t *)(uintptr_t)(Handoff + InfoBytes + NameBytes + LineBytes + CrashBytes);
    TaajMemoryRegion_t *Runtime = (TaajMemoryRegion_t *)(uintptr_t)(Handoff + InfoBytes + NameBytes + LineBytes + CrashBytes + SeedBytes);
    TaajMemoryRegion_t *Regions = Runtime + RUNTIME_REGIONS_MAX;
    uint8_t *EfiMap = (uint8_t *)(Regions + RegionCapacity);

    uint64_t Entry;
    Status = LoadKernel(File, FileSize, Info, &Entry, LineHas(CommandLine, "place=random"),
                        !LineHas(CommandLine, "noslide"));
    if (EFI_ERROR(Status)) FAIL(L"cannot load the kernel", Status);
    BS->FreePool(File);
    /* The place is chosen: its words are not needed again. */
    Forget(g_PlaceSeed, sizeof g_PlaceSeed);

    /* 3: everything else the kernel wants to know. */
    Info->Magic      = TAAJ_BOOT_MAGIC;
    Info->Version    = TAAJ_BOOT_VERSION;
    Info->Size       = sizeof(TaajBootInfo_t);
    Info->BootMethod = TAAJ_BOOT_UEFI;
    Info->AcpiRsdp   = FindAcpi();
    Info->Smbios     = FindSmbios();
    Info->RuntimeServices = (uint64_t)(uintptr_t)ST->RuntimeServices;
    if (CrashSize) {
        memcpy(Crash, CrashBody, CrashSize);
        Info->CrashRecord     = (uint64_t)(uintptr_t)Crash;
        Info->CrashRecordSize = CrashSize;
    }
    FindFramebuffer(&Info->Framebuffer);
    memcpy(Name, LOADER_NAME, sizeof(LOADER_NAME));
    Info->LoaderName = (uint64_t)(uintptr_t)Name;
    if (CommandLine[0]) {
        UINTN N = 0;
        while (CommandLine[N] && N + 1 < LineBytes) { Line[N] = CommandLine[N]; N++; }
        Line[N] = 0;
        Info->CommandLine = (uint64_t)(uintptr_t)Line;
    }
    FindBootDisk(Info);
    /* The firmware's random bytes for the kernel's generator (boot-rng-1):
     * in the handoff block, which the kernel zeroes once it has them. */
    if (g_HaveKernelSeed) {
        memcpy(Seed, g_KernelSeed, sizeof g_KernelSeed);
        Info->RngSeed       = (uint64_t)(uintptr_t)Seed;
        Info->RngSeedLength = sizeof g_KernelSeed;
    }
    Forget(g_KernelSeed, sizeof g_KernelSeed);

    /* 4: page tables, sized to cover all of RAM. */
    MapSize = MapCapacity;
    Status = BS->GetMemoryMap(&MapSize, (EFI_MEMORY_DESCRIPTOR *)EfiMap, &MapKey,
                              &DescriptorSize, &DescriptorVersion);
    if (EFI_ERROR(Status)) FAIL(L"cannot read the memory map", Status);
    uint64_t TopOfRam = FOUR_GIB;
    for (UINTN Offset = 0; Offset + DescriptorSize <= MapSize; Offset += DescriptorSize) {
        EFI_MEMORY_DESCRIPTOR *D = (EFI_MEMORY_DESCRIPTOR *)(EfiMap + Offset);
        int IsRam = D->Type != EfiReservedMemoryType && D->Type != EfiMemoryMappedIO
                    && D->Type != EfiMemoryMappedIOPortSpace;
        uint64_t End = D->PhysicalStart + D->NumberOfPages * EFI_PAGE_SIZE;
        if (IsRam && End > TopOfRam) TopOfRam = End;
    }
    uint64_t Gigabytes = (TopOfRam + ONE_GIB - 1) / ONE_GIB;
    if (Gigabytes > 512) Gigabytes = 512;  /* one PDPT's worth */

    uint64_t Root;
    Status = BuildPageTables(Gigabytes, &Root);
    if (EFI_ERROR(Status)) FAIL(L"no memory for page tables", Status);
    Root = PrepareFiveLevels(Root);

    Print(L"  kernel ");
    PrintDecimal(Info->KernelSize / 1024);
    Print(L" KiB at ");
    PrintHex(Info->KernelPhysical);
    if (g_Moved) {
        Print(L" (moved ");
        PrintDecimal(g_Moved >> 20);
        Print(L" MiB up)");
    }
    if (g_Relocated) {
        Print(L", ");
        PrintDecimal(g_Relocated);
        Print(g_Slide ? L" relocations applied" : L" relocations checked");
    }
    if (g_Slide) {
        Print(L" (virtual ");
        PrintDecimal(g_Slide >> 20);
        Print(L" MiB up)");
    }
    Print(L", entry ");
    PrintHex(Entry);
    Print(L"\r\n  framebuffer ");
    PrintDecimal(Info->Framebuffer.Width);
    Print(L"x");
    PrintDecimal(Info->Framebuffer.Height);
    Print(L" at ");
    PrintHex(Info->Framebuffer.Address);
    Print(L", ACPI RSDP ");
    PrintHex(Info->AcpiRsdp);
    Print(L"\r\n  identity map ");
    PrintDecimal(Gigabytes);
    Print(L" GiB - exiting boot services\r\n");

    /* 5: the final map, then exit. If the key is stale (something
     * allocated in between - firmware timers can), the spec allows only
     * GetMemoryMap and ExitBootServices to be called again. */
    for (int Attempt = 0; ; Attempt++) {
        MapSize = MapCapacity;
        Status = BS->GetMemoryMap(&MapSize, (EFI_MEMORY_DESCRIPTOR *)EfiMap, &MapKey,
                                  &DescriptorSize, &DescriptorVersion);
        if (!EFI_ERROR(Status)) {
            Status = BS->ExitBootServices(Image, MapKey);
            if (!EFI_ERROR(Status)) break;
        }
        if (Attempt == 3) {
            /* Not even printing is allowed now; all that is left is to
             * stop. */
            for (;;) __asm__ volatile("cli; hlt");
        }
    }

    /* 6: no firmware from here on. Nothing may call BS or ST. */
    Info->MemoryMap = (uint64_t)(uintptr_t)Regions;
    Info->MemoryMapCount = TranslateMemoryMap(EfiMap, MapSize, DescriptorSize, Regions);
    Info->RuntimeRegions = (uint64_t)(uintptr_t)Runtime;
    int RuntimeCut = 0;
    Info->RuntimeRegionCount = RuntimeRegions(EfiMap, MapSize, DescriptorSize, Runtime, RUNTIME_REGIONS_MAX, &RuntimeCut);
    Info->MemoryMapFlags = TAAJ_MAP_KINDS | (RuntimeCut ? TAAJ_MAP_RUNTIME_CUT : 0);
    Info->MemoryMapPadding = 0;

    if (g_La57Page) EnterKernelFiveLevels(Entry, (uint64_t)(uintptr_t)Info);
    EnterKernel(Root, Entry, (uint64_t)(uintptr_t)Info);
}

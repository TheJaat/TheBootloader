#include <elf.h>
#include <print.h>
#include <mem.h>
#include <constants.h>
#include <stdint.h>
/* The relocations, as the UEFI loader applies them (K135's BIOS step,
 * k135-bios-1): the same code, host-tested once. */
#define RELOCATE_HAVE_ELF64
#include "../uefi/relocate.h"


// Where load_kernel() staged the raw kernel.elf.
#define KERNEL_ELF_READ 0x300000

// The bootloader itself lives at 0xCC00 and its subsystem buffers run to
// 0x9FFFF. A kernel segment must not land on either, nor on the staging
// buffer we are copying *from*.
#define LOAD_MIN_ADDRESS  0x100000

// e_ident indices and values we care about (not in elf.h)
#define EI_CLASS     4
#define EI_DATA      5
#define EI_VERSION   6
#define ELFCLASS32   1
#define ELFDATA2LSB  1

// Size of kernel.elf on disk, set by load_kernel() in vfs.c. Used only to
// bounds-check the program headers against the buffer we actually read.
extern int g_kernelSize;

// Lowest load address of any PT_LOAD segment.
unsigned int g_kernelAddress;

// One past the highest load address + p_memsz of any PT_LOAD segment.
// This is the value the physical memory manager needs in order to reserve
// the kernel's frames. It is not the same as the size of kernel.elf on
// disk: the file includes the section header table and symbols, and
// excludes .bss.
unsigned int g_kernelEnd;

// The ELF entry point (e_entry). stage2 must jump here rather than to a
// hard-coded address: kernel.ld places .multiboot at 0x100000 and aligns
// .text to the next 4K boundary, so kernel_entry lives at 0x101000.
unsigned int g_kernelEntry;

int load_elf32()
{
	boot_print("[load_elf32], Loading an ELF32 file.\n");

	Elf32_Header *header = (Elf32_Header *)KERNEL_ELF_READ;
	unsigned int  FileSize = (unsigned int)g_kernelSize;

	if (header->e_ident[0] != ELFMAG0 ||
		header->e_ident[1] != ELFMAG1 ||
		header->e_ident[2] != ELFMAG2 ||
		header->e_ident[3] != ELFMAG3)
	{
		boot_print("[load_elf32], Not an ELF file.\n");
		return 0;
	}

	// Reject anything we are not actually able to load, rather than
	// parsing it as if it were a 32-bit little-endian x86 executable.
	if (header->e_ident[EI_CLASS] != ELFCLASS32) {
		boot_print("[load_elf32], Not a 32-bit ELF (EI_CLASS).\n");
		return 0;
	}
	if (header->e_ident[EI_DATA] != ELFDATA2LSB) {
		boot_print("[load_elf32], Not little-endian (EI_DATA).\n");
		return 0;
	}
	if (header->e_machine != EM_386) {
		boot_print("[load_elf32], Not an i386 ELF (e_machine).\n");
		return 0;
	}
	// ET_DYN would need relocation processing, which we do not do.
	if (header->e_type != ET_EXEC) {
		boot_print("[load_elf32], Not an executable ELF (e_type).\n");
		return 0;
	}
	if (header->e_phoff == 0 || header->e_phnum == 0) {
		boot_print("[load_elf32], No program headers.\n");
		return 0;
	}
	// We index program headers with e_phentsize, so it has to be at least
	// as large as the struct we are about to dereference.
	if (header->e_phentsize < sizeof(Elf32_Phdr)) {
		boot_print("[load_elf32], Bad e_phentsize.\n");
		return 0;
	}
	/* Compared without adding to e_phoff, which can wrap past 4 GiB to a
	 * small number and pass (host tests, K129). */
	if (FileSize != 0 &&
		(header->e_phoff > FileSize
		 || (unsigned int)header->e_phnum * header->e_phentsize > FileSize - header->e_phoff)) {
		boot_print("[load_elf32], Program headers run past end of file.\n");
		return 0;
	}

	unsigned int Lowest   = 0xFFFFFFFF;
	unsigned int Highest  = 0;
	int          Loaded   = 0;

	for (int i = 0; i < header->e_phnum; i++)
	{
		Elf32_Phdr *phdr = (Elf32_Phdr *)((unsigned char *)header
			+ header->e_phoff + i * header->e_phentsize);

		if (phdr->p_type != PT_LOAD) {
			continue;
		}

		// Zero-size segments carry nothing and would only skew the span.
		if (phdr->p_memsz == 0) {
			continue;
		}

		// Load at the *physical* address. GNU ld sets p_paddr == p_vaddr
		// unless the linker script uses AT(), so this is identical to the
		// old p_vaddr behaviour today - but it is what keeps this loader
		// working if the kernel ever moves to a higher-half layout.
		unsigned int Dest = phdr->p_paddr;
		unsigned int End  = Dest + phdr->p_memsz;

		// Overflow, and anything that would land on the bootloader, its
		// buffers, or the staging copy we are reading from.
		if (End < Dest) {
			boot_print("[load_elf32], Segment address overflows.\n");
			return 0;
		}
		if (Dest < LOAD_MIN_ADDRESS) {
			boot_print("[load_elf32], Segment below 1mB, refusing.\n");
			return 0;
		}
		if (Dest < (KERNEL_ELF_READ + FileSize) && End > KERNEL_ELF_READ) {
			boot_print("[load_elf32], Segment overlaps the ELF staging buffer.\n");
			return 0;
		}

		// The bytes we are about to read must actually be inside the file.
		if (phdr->p_filesz > phdr->p_memsz) {
			boot_print("[load_elf32], p_filesz > p_memsz.\n");
			return 0;
		}
		if (FileSize != 0 && (phdr->p_offset > FileSize
				|| phdr->p_filesz > FileSize - phdr->p_offset)) {
			boot_print("[load_elf32], Segment runs past end of file.\n");
			return 0;
		}


		unsigned char *src = (unsigned char *)KERNEL_ELF_READ + phdr->p_offset;
		unsigned char *dst = (unsigned char *)Dest;

		memcpyb(dst, src, phdr->p_filesz);
		memsetb(dst + phdr->p_filesz, 0, phdr->p_memsz - phdr->p_filesz);

		if (Dest < Lowest) {
			Lowest = Dest;
		}
		if (End > Highest) {
			Highest = End;
		}
		Loaded++;
	}

	if (Loaded == 0) {
		boot_print("[load_elf32], No loadable segments found.\n");
		return 0;
	}

	// The entry point must fall inside something we actually loaded.
	if (header->e_entry < Lowest || header->e_entry >= Highest) {
		boot_print("[load_elf32], e_entry is outside the loaded image.\n");
		return 0;
	}

	g_kernelAddress = Lowest;
	g_kernelEnd     = Highest;
	g_kernelEntry   = header->e_entry;

	boot_print("[load_elf32], Loading Elf32 done.\n");
	return 1;
}

/* ---- 64-bit kernels ------------------------------------------------ */

#define ELFCLASS64   2

/* Where the long-mode page tables map the kernel window: virtual
 * KERNEL_WINDOW + x is physical x, for x below KERNEL_WINDOW_SIZE. Must
 * match longmode.c, and the TaajBoot contract in taajboot.h. */
#define KERNEL_WINDOW      0xFFFFFFFF80000000ULL
#define KERNEL_WINDOW_SIZE 0x40000000ULL        /* 1 GiB */

/* A 64-bit kernel's segments may go anywhere from 1 MiB up to 1 GiB:
 * the kernel window maps 1 GiB, and an identity-mapped one stays below it
 * too, so that every address here fits the 32-bit pointers this code runs
 * with. Within that, only memory the firmware calls usable (K130). */
#define LOAD_MAX_ADDRESS   KERNEL_WINDOW_SIZE

/* The most loadable segments a 64-bit kernel may have (TheTaaJ's has
 * four or five): kept between the two passes of load_elf64. */
#define ELF64_SEGMENTS_MAX 16
#define TWO_MIB            0x200000ULL
/* Set by load_elf64, read by stage2.asm and longmode.c. */
unsigned int       g_kernelIs64;
/* How far up from its linked place the kernel was put (K135): a whole
 * number of 2 MiB; longmode.c maps the window there. 0 = linked place. */
unsigned long long g_kernelMoved;

/* How far up the kernel's virtual addresses were moved from where they
 * are linked (K135's BIOS step, k135-bios-1): a random whole number of
 * the window's 2 MiB pages, never 0, the image staying in the window's
 * gigabyte - as the UEFI loader does since k135-kaslr-3. longmode.c
 * maps the window for it; the boot info's KernelVirtual tells the
 * kernel. 0 for a kernel that cannot be relocated (ET_EXEC), or one
 * with a segment outside the window. The BIOS loader has no command
 * line a person types, so no "noslide": a debugging boot at the linked
 * addresses goes through the UEFI loader's menu (and gdb follows a
 * slide anyway, by qOffsets). */
unsigned long long g_kernelSlide;

/* How many relocations were applied (or checked, with no slide). */
unsigned long long g_kernelRelocated;

/* A random number for the slide: RDRAND where the CPU has it (CPUID 1,
 * ECX bit 30), the time-stamp counter always - the UEFI loader's
 * Entropy(), here for the 32-bit stage 2. Stage 2 runs on CPUs that
 * have long mode, which all have RDTSC and CPUID. */
static uint32_t entropy(void)
{
	uint32_t low, high, a = 1, b, c = 0, d;
	__asm__ volatile("rdtsc" : "=a"(low), "=d"(high));
	uint64_t x = ((uint64_t)high << 32) | low;
	__asm__ volatile("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
	if (c & (1u << 30)) {
		for (int i = 0; i < 10; i++) {
			uint32_t r;
			unsigned char ok;
			__asm__ volatile("rdrand %0; setc %1" : "=r"(r), "=qm"(ok));
			if (ok) { x ^= (uint64_t)r << 16; break; }
		}
	}
	/* splitmix64's finish: every bit of x moves every bit of the answer. */
	x += 0x9E3779B97F4A7C15ULL;
	x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
	x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
	x ^= x >> 31;
	return (uint32_t)(x >> 32) ^ (uint32_t)x;
}
unsigned long long g_kernelEntry64;
unsigned long long g_kernelVirtual;     /* virtual address of g_kernelAddress */

/* The kernel file's first 64 bytes, read by load_kernel (vfs.c): its ELF
 * header, whichever class. */
unsigned char g_kernelHead[64];

/* vfs.c: `size` bytes of the kernel's file from `offset` into `dest`; the
 * count read, or -1. The host tests give their own (K130). */
int kernel_read(void *dest, unsigned int size, unsigned int offset);

/* stage2.asm's MultiBoot structure: the firmware's memory map, as
 * LoadMemoryMap stored it in real mode (longmode.c reads the same). */
extern unsigned char BootHeader[];
#define MB_MEMMAP_LENGTH (11 * 4)
#define MB_MEMMAP_ADDR   (12 * 4)

/* Whether [base, end) is all in memory the firmware calls usable (E820
 * type 1): a kernel segment or a ramdisk put anywhere else would land on
 * a device, ACPI's tables or a hole. Regions next to each other count as
 * one; anything overlapping a region not usable fails. */
int usable_memory(unsigned long long base, unsigned long long end)
{
    typedef struct {
        unsigned long long Base, Length;
        unsigned int Type, Acpi, Pad[2];
    } E820;
    const E820 *map = (const E820 *)*(unsigned int *)(BootHeader + MB_MEMMAP_ADDR);
    unsigned int count = *(unsigned int *)(BootHeader + MB_MEMMAP_LENGTH);
    unsigned long long at = base;

    if (end <= base) {
        return end == base;
    }
    /* Walk forward from `base`: each step, a usable region holding `at`
     * moves it to that region's end. At most `count` steps. */
    for (unsigned int step = 0; step <= count && at < end; step++) {
        int moved = 0;
        for (unsigned int i = 0; i < count; i++) {
            unsigned long long rbase = map[i].Base, rend = map[i].Base + map[i].Length;
            if (map[i].Type == 1 && rbase <= at && at < rend) {
                at = rend;
                moved = 1;
            }
        }
        if (!moved) {
            return 0;
        }
    }
    if (at < end) {
        return 0;
    }
    for (unsigned int i = 0; i < count; i++) {
        unsigned long long rbase = map[i].Base, rend = map[i].Base + map[i].Length;
        if (map[i].Type != 1 && rbase < end && base < rend) {
            return 0; /* a region also called something else */
        }
    }
    return 1;
}

static int load_elf64(void)
{
	Elf64_Header *header = (Elf64_Header *)g_kernelHead;
	unsigned int  FileSize = (unsigned int)g_kernelSize;
	unsigned long long Lowest = ~0ULL, Highest = 0, LowestVirtual = 0;
	int Loaded = 0, EntryFound = 0;

	boot_print("[load_elf64], Loading an ELF64 file.\n");

	if (header->e_ident[EI_DATA] != ELFDATA2LSB) {
		boot_print("[load_elf64], Not little-endian (EI_DATA).\n");
		return 0;
	}
	if (header->e_machine != EM_X86_64) {
		boot_print("[load_elf64], Not an x86_64 ELF (e_machine).\n");
		return 0;
	}
	/* ET_DYN too (K135): the kernel is linked position-independent,
	 * at the window's address, and its file holds the linked addresses
	 * (-z apply-dynamic-relocs). This loader puts it where it is linked
	 * - virtually; physically it may move it 2 MiB steps up - so it
	 * applies none of its relocations. */
	if (header->e_type != ET_EXEC && header->e_type != ET_DYN) {
		boot_print("[load_elf64], Not an executable ELF (e_type).\n");
		return 0;
	}
	if (header->e_phoff == 0 || header->e_phnum == 0
		|| header->e_phentsize < sizeof(Elf64_Phdr)) {
		boot_print("[load_elf64], Bad program header table.\n");
		return 0;
	}
	/* As in load_elf32: no addition that can wrap past 2^64. */
	if (header->e_phoff > FileSize
			|| (unsigned long long)header->e_phnum * header->e_phentsize > FileSize - header->e_phoff) {
		boot_print("[load_elf64], Program headers run past end of file.\n");
		return 0;
	}

	/* First pass: every loadable segment checked and kept, and the span
	 * they cover found - before anything is written, so that the kernel
	 * can be moved (K135) if the place it is linked for is not free. */
	static Elf64_Phdr Kept[ELF64_SEGMENTS_MAX];
	int Movable = 1;
	Elf64_Phdr Dynamic;
	int Dynamics = 0;
	for (int i = 0; i < header->e_phnum; i++) {
		/* One program header at a time, from the file: the table may be
		 * anywhere in it, and no buffer holds the file any more. */
		Elf64_Phdr ph;
		unsigned int at = (unsigned int)header->e_phoff + (unsigned int)i * header->e_phentsize;
		if (kernel_read(&ph, sizeof(ph), at) != (int)sizeof(ph)) {
			boot_print("[load_elf64], A program header could not be read.\n");
			return 0;
		}
		Elf64_Phdr *phdr = &ph;
		unsigned long long Dest = phdr->p_paddr;
		unsigned long long End  = Dest + phdr->p_memsz;

		/* The dynamic table's header, for the relocations (K135). */
		if (phdr->p_type == PT_DYNAMIC) {
			if (Dynamics++ == 0) {
				Dynamic = ph;
			}
			continue;
		}
		if (phdr->p_type != PT_LOAD || phdr->p_memsz == 0) {
			continue;
		}

		/* Above the loader, below 1 GiB (K130: it was below the 3 MiB
		 * where the whole file used to be staged). */
		if (End < Dest || Dest < LOAD_MIN_ADDRESS || End > LOAD_MAX_ADDRESS) {
			boot_print("[load_elf64], Segment outside 1 MiB .. 1 GiB, refusing.\n");
			return 0;
		}

		/* The segment has to be reachable through one of the two
		 * mappings longmode.c builds. Checking here turns a mislinked
		 * kernel into a message instead of a silent triple fault. */
		if (phdr->p_vaddr != Dest
			&& !(phdr->p_vaddr == Dest + KERNEL_WINDOW && End <= KERNEL_WINDOW_SIZE)) {
			boot_print("[load_elf64], Segment is neither identity- nor window-mapped.\n");
			return 0;
		}
		/* Only a kernel all in the window can be moved: the window is
		 * mapped wherever it is put, an identity-mapped segment only
		 * where it was linked. */
		if (phdr->p_vaddr == Dest) {
			Movable = 0;
		}

		if (phdr->p_filesz > phdr->p_memsz
			|| (FileSize != 0 && (phdr->p_offset > FileSize
				|| phdr->p_filesz > FileSize - phdr->p_offset))) {
			boot_print("[load_elf64], Segment runs past end of file.\n");
			return 0;
		}

		if (Loaded == ELF64_SEGMENTS_MAX) {
			boot_print("[load_elf64], More loadable segments than the loader keeps.\n");
			return 0;
		}
		Kept[Loaded++] = ph;
		if (Dest < Lowest) {
			Lowest = Dest;
			LowestVirtual = phdr->p_vaddr;
		}
		if (End > Highest) {
			Highest = End;
		}
		/* e_entry is virtual, so it is checked against virtual ranges. */
		if (header->e_entry >= phdr->p_vaddr
			&& header->e_entry < phdr->p_vaddr + phdr->p_memsz) {
			EntryFound = 1;
		}
	}

	if (Loaded == 0) {
		boot_print("[load_elf64], No loadable segments found.\n");
		return 0;
	}
	if (!EntryFound) {
		boot_print("[load_elf64], e_entry is outside the loaded image.\n");
		return 0;
	}

	/* Where: the linked place if every segment is in usable memory there;
	 * if not, and the kernel is all in the window, the first whole number
	 * of 2 MiB up (the window's pages) where they all are, inside the
	 * window's gigabyte (K135 - as the UEFI loader does; before, a
	 * machine with anything at the linked place could not boot it). */
	unsigned long long Moved = 0;
	for (;;) {
		int Fits = Highest + Moved <= LOAD_MAX_ADDRESS;
		for (int i = 0; i < Loaded && Fits; i++) {
			Fits = usable_memory(Kept[i].p_paddr + Moved, Kept[i].p_paddr + Kept[i].p_memsz + Moved);
		}
		if (Fits) {
			break;
		}
		if (!Movable || Highest + Moved + TWO_MIB > LOAD_MAX_ADDRESS) {
			boot_print(Movable
				? "[load_elf64], Segment is not all in usable memory, at its place or any 2 MiB step up, refusing.\n"
				: "[load_elf64], Segment is not all in usable memory, refusing.\n");
			return 0;
		}
		Moved += TWO_MIB;
	}
	if (Moved) {
		boot_print("[load_elf64], The linked place is not free: the kernel moved up.\n");
	}

	/* Second pass: each segment's bytes straight from the file to their
	 * place, then the rest of it (its .bss) zeroed. */
	for (int i = 0; i < Loaded; i++) {
		Elf64_Phdr *phdr = &Kept[i];
		unsigned long long Dest = phdr->p_paddr + Moved;
		if (phdr->p_filesz != 0
			&& kernel_read((void *)(unsigned int)Dest, (unsigned int)phdr->p_filesz,
			               (unsigned int)phdr->p_offset) != (int)phdr->p_filesz) {
			boot_print("[load_elf64], A segment could not be read.\n");
			return 0;
		}
		memsetb((void *)(unsigned int)(Dest + phdr->p_filesz), 0,
			(int)(phdr->p_memsz - phdr->p_filesz));
	}

	/* The virtual move (K135's BIOS step): one of the 2 MiB steps up
	 * that keep all of the image in the window's gigabyte, never 0, for
	 * a kernel linked position-independent and all in the window. The
	 * sizes are all below 1 GiB, so 32-bit arithmetic: stage 2 has no
	 * 64-bit division. */
	unsigned long long Slide = 0;
	unsigned int Slides = (unsigned int)((KERNEL_WINDOW_SIZE - Highest) >> 21);  /* / TWO_MIB */
	if (header->e_type == ET_DYN && Movable && Slides > 0) {
		Slide = (unsigned long long)(1 + entropy() % Slides) * TWO_MIB;
	}

	/* Its relocations, applied where its bytes now are - checked with no
	 * slide too, every boot: each word must hold its linked address, or
	 * the kernel is damaged and is not run. Nothing is written unless
	 * all of them are good. */
	unsigned long long Relocated = 0;
	const char *Why = RelocateKernel((uint8_t *)(unsigned int)(Lowest + Moved), LowestVirtual,
	                                 Highest - Lowest, &Dynamic, Dynamics == 1 ? 1 : 0, Slide, &Relocated);
	if (Dynamics > 1) {
		Why = "two PT_DYNAMIC headers";
	}
	if (Why) {
		boot_print("[load_elf64], The kernel's relocations: ");
		boot_print((unsigned char *)Why);
		boot_print(", refusing.\n");
		return 0;
	}
	if (Slide) {
		boot_print("[load_elf64], Its addresses moved up (K135), MiB: 0x");
		boot_print_hex((unsigned int)(Slide >> 20));
		boot_print("\n");
	}

	g_kernelMoved   = Moved;
	g_kernelSlide   = Slide;
	g_kernelRelocated = Relocated;
	g_kernelAddress = (unsigned int)(Lowest + Moved);
	g_kernelEnd     = (unsigned int)(Highest + Moved);
	g_kernelVirtual = LowestVirtual + Slide;
	g_kernelEntry64 = header->e_entry + Slide;
	g_kernelIs64    = 1;

	boot_print("[load_elf64], Loading Elf64 done.\n");
	return 1;
}

/* load_elf
 * Loads whatever kernel load_kernel() staged: ELF32 boots the 32-bit
 * kernel exactly as before, ELF64 sets g_kernelIs64 so stage2 takes the
 * long-mode path. Returns 1 on success, 0 on failure. */
int load_elf(void)
{
	/* The header load_kernel read (K130); for a 32-bit kernel the same
	 * bytes are also at the start of the staged file. */
	unsigned char *ident = g_kernelHead;

	g_kernelIs64 = 0;

	if (ident[0] != ELFMAG0 || ident[1] != ELFMAG1
		|| ident[2] != ELFMAG2 || ident[3] != ELFMAG3) {
		boot_print("[load_elf], Not an ELF file.\n");
		return 0;
	}
	if (ident[EI_CLASS] == ELFCLASS64) {
		return load_elf64();
	}
	return load_elf32();
}
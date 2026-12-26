#ifndef __TAAJBOOT_H__
#define __TAAJBOOT_H__

/* The TaajBoot protocol: what every TheTaaJ bootloader hands a 64-bit
 * kernel.
 *
 * The kernel must not know or care how it was booted. BIOS, UEFI and,
 * later, U-Boot loaders each do whatever their firmware demands and
 * then fill in this one structure. A new way to boot is then a new
 * loader, never a change to the kernel.
 *
 * Rules that keep it stable across loaders, compilers and versions:
 *
 *   - fixed-width fields only, with explicit padding, so C (32-bit and
 *     64-bit) and Rust agree on every offset. The kernel's Rust mirror
 *     (kernel64/src/bootinfo.rs) asserts the offsets at compile time.
 *   - every address is a PHYSICAL address in a 64-bit field, even when
 *     the loader is 32-bit code
 *   - fields are only ever appended. `Size` lets a newer kernel tell
 *     which fields an older loader filled in.
 *
 * Machine state on entry to the kernel (x86_64):
 *
 *   - 64-bit long mode, interrupts disabled, no IDT the kernel may rely
 *     on
 *   - RDI = physical address of the TaajBootInfo
 *   - paging on, with two mappings, both using 2 MiB pages:
 *       identity      virtual 0 .. N -> physical 0 .. N, where N is at
 *                     least 4 GiB (the UEFI loader maps all of RAM)
 *       kernel window virtual 0xFFFFFFFF80000000 + x -> physical x,
 *                     for x in 0 .. 1 GiB
 *     The identity map exists so the kernel can read this structure and
 *     the framebuffer before it has page tables of its own. It should
 *     build its own and stop relying on these early.
 *   - this structure, the memory map and the page tables in use at entry
 *     are below 4 GiB, and are memory the kernel must not hand out until
 *     it has switched to its own page tables:
 *       BIOS  all of it lives below 1 MiB
 *       UEFI  all of it is in TAAJ_MEMORY_LOADER regions
 *     The kernel image itself is in a LOADER (UEFI) or USABLE (BIOS)
 *     region; KernelPhysical/KernelSize say where.
 *   - the stack pointer is valid but tiny; set up a stack before
 *     anything else.
 */

#include <stdint.h>

/* "TAAJBOOT" as little-endian bytes. */
#define TAAJ_BOOT_MAGIC         0x544F4F424A414154ULL
#define TAAJ_BOOT_VERSION       1

#define TAAJ_BOOT_BIOS          1
#define TAAJ_BOOT_UEFI          2

/* Memory region types. 1-5 match the BIOS E820 types on purpose, so the
 * BIOS loader passes them through unchanged; UEFI types are translated
 * into these. A kernel must treat any type it does not know as reserved. */
#define TAAJ_MEMORY_USABLE      1
#define TAAJ_MEMORY_RESERVED    2
#define TAAJ_MEMORY_ACPI_RECLAIMABLE 3
#define TAAJ_MEMORY_ACPI_NVS    4
#define TAAJ_MEMORY_BAD         5
/* Not E820: memory the loader allocated for the kernel - this structure,
 * the memory map, the entry page tables, the kernel image. Reclaimable
 * once the kernel no longer needs any of it. */
#define TAAJ_MEMORY_LOADER      6
/* Added with TheTaaJ platform-dev-1: kinds that were reserved before,
 * each never RAM for the kernel and never a device's (a kernel that does
 * not know them takes them as reserved, as the rule above says; one
 * that does refuses them to anything that asks for "reserved" memory):
 *   PERSISTENT     E820 7 and 12, EfiPersistentMemory: an NVDIMM's
 *                  memory - data that outlives the boot
 *   UNACCEPTED     EfiUnacceptedMemoryType: a confidential VM's memory
 *                  not yet accepted
 *   SOFT_RESERVED  E820 0xEFFFFFFF, UEFI memory with EFI_MEMORY_SP:
 *                  memory set aside for a purpose (a GPU's, CXL's)
 *   FIRMWARE       EfiReservedMemoryType: the firmware's own
 * MemoryMapFlags (below) says a loader gives them. */
#define TAAJ_MEMORY_PERSISTENT  7
#define TAAJ_MEMORY_UNACCEPTED  8
#define TAAJ_MEMORY_SOFT_RESERVED 9
#define TAAJ_MEMORY_FIRMWARE    10

/* MemoryMapFlags (platform-dev-1). */
#define TAAJ_MAP_KINDS          1   /* kinds 7-10 are given, not folded into 2 */
#define TAAJ_MAP_CUT            2   /* entries were left out: the map is short */
#define TAAJ_MAP_RUNTIME_CUT    4   /* runtime regions were left out */

/* The kinds of the runtime services' regions (K224): their code, their
 * data, and the devices they reach (a variable store's flash). */
#define TAAJ_RUNTIME_CODE 1
#define TAAJ_RUNTIME_DATA 2
#define TAAJ_RUNTIME_MMIO 3

typedef struct _TaajMemoryRegion {
    uint64_t Base;
    uint64_t Length;
    uint32_t Type;
    uint32_t Reserved;
} TaajMemoryRegion_t;                           /* 24 bytes */

typedef struct _TaajFramebuffer {
    uint64_t Address;           /* physical; 0 = no framebuffer */
    uint32_t Width;             /* pixels */
    uint32_t Height;
    uint32_t Pitch;             /* bytes per line - NOT Width * 4 */
    uint8_t  Bpp;
    uint8_t  RedSize,   RedShift;
    uint8_t  GreenSize, GreenShift;
    uint8_t  BlueSize,  BlueShift;
    uint8_t  Reserved;
    uint32_t Padding;
} TaajFramebuffer_t;                            /* 32 bytes */

typedef struct _TaajBootInfo {
    uint64_t Magic;             /*   0  TAAJ_BOOT_MAGIC                 */
    uint32_t Version;           /*   8  TAAJ_BOOT_VERSION                */
    uint32_t Size;              /*  12  sizeof(TaajBootInfo_t)           */

    uint64_t KernelPhysical;    /*  16  lowest physical byte loaded      */
    uint64_t KernelVirtual;     /*  24  where that byte is mapped        */
    uint64_t KernelSize;        /*  32  span of the image, .bss included */

    uint64_t RamdiskAddress;    /*  40  physical; 0 = none               */
    uint64_t RamdiskSize;       /*  48                                   */

    uint64_t MemoryMap;         /*  56  physical TaajMemoryRegion_t[]    */
    uint32_t MemoryMapCount;    /*  64                                   */
    uint32_t BootMethod;        /*  68  TAAJ_BOOT_BIOS / TAAJ_BOOT_UEFI   */

    uint64_t AcpiRsdp;          /*  72  physical; 0 = not found          */
    uint64_t DeviceTree;        /*  80  physical; 0 = none (x86)         */
    uint64_t CommandLine;       /*  88  physical C string; 0 = none      */

    TaajFramebuffer_t Framebuffer; /* 96                                 */

    uint64_t LoaderName;        /* 128  physical C string                */

    /* Added after the first 136 bytes (TheTaaJ K227): a kernel reads it
     * only when Size says it is there, so a kernel started by an older
     * loader goes on without it. */
    uint64_t Smbios;            /* 136  physical SMBIOS entry point;
                                        0 = the kernel looks for one     */

    /* Added with K224 (TheTaaJ crash-rec-1); a kernel reads them only
     * when Size says they are there. The last boot's crash record
     * (uefi/crashrec.h), checked by the loader and taken out of the
     * firmware's variable - in the loader's own memory, to be copied: */
    uint64_t CrashRecord;       /* 144  physical; 0 = none                */
    uint32_t CrashRecordSize;   /* 152  bytes, the whole record           */
    /* The firmware's runtime services, for a kernel that writes the next
     * record with SetVariable. The table, and the memory they use, which
     * must be mapped where it is (the loader does not move them with
     * SetVirtualAddressMap): their code and data are in the memory map
     * as reserved, never handed out. */
    uint32_t RuntimeRegionCount;/* 156                                   */
    uint64_t RuntimeServices;   /* 160  physical EFI_RUNTIME_SERVICES;
                                        0 = none (BIOS)                  */
    uint64_t RuntimeRegions;    /* 168  physical TaajMemoryRegion_t[],
                                        Type a TAAJ_RUNTIME_*            */

    /* Added with TheTaaJ K78 (usb-disk-2); a kernel reads them only
     * when Size says they are there. The disk this system booted from,
     * as written on it - not where it was found (the firmware's order
     * of disks is no identity): the MBR's disk signature (4 bytes) or
     * GPT's disk GUID (16), as headers/boot/bootdisk.h reads them. A
     * USB stick driver picks the system's disk by it. */
    uint32_t BootDiskKind;      /* 176  TAAJ_BOOT_DISK_*; NONE = not
                                        known (a CD, a disk without one) */
    uint32_t BootDiskLength;    /* 180  bytes of BootDiskId used: 4, 16  */
    uint8_t  BootDiskId[16];    /* 184  as on the disk; the rest zero    */

    /* Added with TheTaaJ K78 (usb-volid-1); a kernel reads them only
     * when Size says they are there. The boot disk's TaajFS volume id
     * (TaajFS version 20), as bootdisk.h's BootDiskVolumeIdOfDisk reads
     * it: the system's volume wherever it is copied, not only the disk
     * it is on. */
    uint32_t BootVolumeIdLength;/* 200  16, or 0: none                   */
    uint8_t  BootVolumeId[16];  /* 204                                   */
    uint32_t BootVolumePadding; /* 220  0                                */

    /* Added with TheTaaJ boot-rng-1; a kernel reads them only when Size
     * says they are there. Random bytes from the firmware
     * (EFI_RNG_PROTOCOL) for the kernel's generator, in a buffer of the
     * loader's own, not in this structure: the kernel copies them, then
     * zeroes that buffer, so they are nowhere once in its key. 0 and 0:
     * none (BIOS, or firmware with no random source). */
    uint64_t RngSeed;           /* 224  physical; 0 = none               */
    uint32_t RngSeedLength;     /* 232  bytes there: 32, or 0            */
    uint32_t RngSeedPadding;    /* 236  0                                */

    /* Added with TheTaaJ platform-dev-1; a kernel reads them only when
     * Size says they are there. What the memory map is: TAAJ_MAP_*. A
     * kernel started by a loader without them cannot tell persistent,
     * unaccepted or the firmware's memory from a device's reserved
     * range, nor a cut map from a whole one. */
    uint32_t MemoryMapFlags;    /* 240                                   */
    uint32_t MemoryMapPadding;  /* 244  0                                */
} TaajBootInfo_t;                               /* 248 bytes */

#define TAAJ_BOOT_DISK_NONE     0
#define TAAJ_BOOT_DISK_MBR      1   /* MBR disk signature, bytes 440-443 */
#define TAAJ_BOOT_DISK_GPT      2   /* GPT header's disk GUID            */

/* The same promise the Rust side makes, checked here too: if a field
 * is ever added in the middle, both sides fail to compile. The Rust
 * mirror is the first 136 bytes; `smbios()`, `crash_record()`,
 * `runtime_services()`, `boot_disk()`, `boot_volume()`,
 * `rng_seed()` and `memory_map_flags()` read the fields after them. */
typedef char TaajBootInfoSizeCheck[(sizeof(TaajBootInfo_t) == 248) ? 1 : -1];
typedef char TaajFramebufferSizeCheck[(sizeof(TaajFramebuffer_t) == 32) ? 1 : -1];
typedef char TaajMemoryRegionSizeCheck[(sizeof(TaajMemoryRegion_t) == 24) ? 1 : -1];

#endif /* __TAAJBOOT_H__ */

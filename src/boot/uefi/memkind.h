/* memkind.h - what kind of memory each UEFI descriptor is, in the
 * TaajBoot protocol's kinds (taajboot.h). Pure C, so that the host tests
 * run it (tests/memkind_test.c). Needs efi.h and taajboot.h first. */
#ifndef TAAJ_UEFI_MEMKIND_H
#define TAAJ_UEFI_MEMKIND_H

/* Memory set aside for a purpose (UEFI 2.8's EFI_MEMORY_SP): not RAM to
 * hand out, whatever its type says (platform-dev-1). */
#define EFI_MEMORY_SP (1ULL << 18)

/* UEFI has 16 memory types; the kernel wants the protocol's handful. */
static inline uint32_t TranslateType(uint32_t EfiType, uint64_t Attribute)
{
    if (Attribute & EFI_MEMORY_SP) {
        return TAAJ_MEMORY_SOFT_RESERVED;
    }
    switch (EfiType) {
    case EfiConventionalMemory:
    /* Boot services memory is free once they have exited - which, when
     * the kernel reads this map, they have. */
    case EfiBootServicesCode:
    case EfiBootServicesData:
    /* This loader's own code: dead once the kernel runs. */
    case EfiLoaderCode:
        return TAAJ_MEMORY_USABLE;
    /* What this loader allocated for the kernel: the kernel image, the
     * boot info, the memory map, the page tables in use at entry. */
    case EfiLoaderData:
        return TAAJ_MEMORY_LOADER;
    case EfiACPIReclaimMemory:
        return TAAJ_MEMORY_ACPI_RECLAIMABLE;
    case EfiACPIMemoryNVS:
        return TAAJ_MEMORY_ACPI_NVS;
    case EfiUnusableMemory:
        return TAAJ_MEMORY_BAD;
    /* Kinds of their own (platform-dev-1): never RAM, never a device's. */
    case EfiPersistentMemory:
        return TAAJ_MEMORY_PERSISTENT;
    case EfiUnacceptedMemoryType:
        return TAAJ_MEMORY_UNACCEPTED;
    case EfiReservedMemoryType:
        return TAAJ_MEMORY_FIRMWARE;
    default:
        /* Runtime services (the firmware still uses those), MMIO, PAL
         * code, and anything newer than this code. */
        return TAAJ_MEMORY_RESERVED;
    }
}

#endif

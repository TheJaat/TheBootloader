/* runtime.h - the memory UEFI's runtime services use, for a kernel that
 * calls them (K224: SetVariable, to keep the crash record in TaajCrash).
 *
 * Neither loader calls SetVirtualAddressMap, so the firmware keeps its
 * physical addresses after ExitBootServices: a kernel that calls it must
 * map every descriptor the firmware marks EFI_MEMORY_RUNTIME where it is
 * - code executable, devices (the flash that keeps the variables)
 * uncached. Both loaders hand that list over: the PC's in the TaajBoot
 * info (main.c), AArch64's in /chosen (aarch64.c). Only computes, so it
 * may run after ExitBootServices. Needs efi.h and taajboot.h first. */
#ifndef TAAJ_UEFI_RUNTIME_H
#define TAAJ_UEFI_RUNTIME_H

#define EFI_MEMORY_RUNTIME (1ULL << 63)
/* The most regions handed over. OVMF and AAVMF have 10 to 20. */
#define RUNTIME_REGIONS_MAX 64

/* What a runtime descriptor holds, as the kernel maps it. */
static inline uint32_t RuntimeKind(uint32_t EfiType)
{
    if (EfiType == EfiRuntimeServicesCode) return TAAJ_RUNTIME_CODE;
    if (EfiType == EfiMemoryMappedIO || EfiType == EfiMemoryMappedIOPortSpace) return TAAJ_RUNTIME_MMIO;
    return TAAJ_RUNTIME_DATA;
}

#endif

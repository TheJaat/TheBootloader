/* memkind_test.c - the UEFI loader's memory kinds (memkind.h,
 * TheTaaJ platform-dev-1): persistent, unaccepted, soft-reserved and the
 * firmware's own memory each a kind of its own, which the kernel never
 * takes as RAM nor gives as a device's; the rest as before. */

#include "harness.h"
#include "../src/boot/uefi/efi.h"
#include "../headers/boot/taajboot.h"
#include "../src/boot/uefi/memkind.h"

void memkind_tests(void)
{
    CHECK(TranslateType(EfiConventionalMemory, 0) == TAAJ_MEMORY_USABLE, "free memory: usable");
    CHECK(TranslateType(EfiBootServicesData, 0) == TAAJ_MEMORY_USABLE, "boot services' memory: usable once they are gone");
    CHECK(TranslateType(EfiLoaderData, 0) == TAAJ_MEMORY_LOADER, "the loader's");
    CHECK(TranslateType(EfiACPIReclaimMemory, 0) == TAAJ_MEMORY_ACPI_RECLAIMABLE, "ACPI's tables");
    CHECK(TranslateType(EfiACPIMemoryNVS, 0) == TAAJ_MEMORY_ACPI_NVS, "ACPI NVS");
    CHECK(TranslateType(EfiUnusableMemory, 0) == TAAJ_MEMORY_BAD, "bad memory");
    CHECK(TranslateType(EfiPersistentMemory, 0) == TAAJ_MEMORY_PERSISTENT, "persistent memory: a kind of its own");
    CHECK(TranslateType(EfiUnacceptedMemoryType, 0) == TAAJ_MEMORY_UNACCEPTED, "unaccepted memory: a kind of its own");
    CHECK(TranslateType(EfiReservedMemoryType, 0) == TAAJ_MEMORY_FIRMWARE, "the firmware's reserved memory: a kind of its own");
    CHECK(TranslateType(EfiConventionalMemory, EFI_MEMORY_SP) == TAAJ_MEMORY_SOFT_RESERVED, "memory set aside for a purpose: not usable");
    CHECK(TranslateType(EfiRuntimeServicesData, 0) == TAAJ_MEMORY_RESERVED, "runtime services' memory: reserved");
    CHECK(TranslateType(EfiMemoryMappedIO, 0) == TAAJ_MEMORY_RESERVED, "a device's: reserved");
    CHECK(TranslateType(0x7FFFFFFF, 0) == TAAJ_MEMORY_RESERVED, "a type newer than this code: reserved");
}

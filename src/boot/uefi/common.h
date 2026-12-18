/* common.h - what both UEFI loaders need: the x86_64 one (main.c) and
 * the AArch64 one (aarch64.c).
 *
 * Each loader is a single C file, so these are definitions, not
 * declarations: the file that includes this gets its own copy. */
#ifndef __UEFI_COMMON_H__
#define __UEFI_COMMON_H__

#include <stdint.h>
#include <stddef.h>

#include "efi.h"
#include "bootdisk.h"

static EFI_SYSTEM_TABLE  *ST;
static EFI_BOOT_SERVICES *BS;
static EFI_HANDLE         Image;

/* ---- what a freestanding C program must supply itself --------------- */

/* The compiler may turn struct copies and zeroing loops into calls to
 * these, even with -ffreestanding, so they must exist. */
void *memset(void *Dest, int Value, size_t Count)
{
    uint8_t *D = Dest;
    while (Count--) *D++ = (uint8_t)Value;
    return Dest;
}

void *memcpy(void *Dest, const void *Source, size_t Count)
{
    uint8_t *D = Dest;
    const uint8_t *S = Source;
    while (Count--) *D++ = *S++;
    return Dest;
}

static int GuidEqual(const EFI_GUID *A, const EFI_GUID *B)
{
    const uint8_t *X = (const uint8_t *)A, *Y = (const uint8_t *)B;
    for (size_t i = 0; i < sizeof(EFI_GUID); i++) {
        if (X[i] != Y[i]) return 0;
    }
    return 1;
}

/* ---- console ---------------------------------------------------------- */

static void Print(const CHAR16 *Text)
{
    ST->ConOut->OutputString(ST->ConOut, (CHAR16 *)Text);
}

static void PrintHex(uint64_t Value)
{
    CHAR16 Buffer[19];
    int i = 18;
    Buffer[i] = 0;
    do {
        Buffer[--i] = L"0123456789abcdef"[Value & 0xF];
        Value >>= 4;
    } while (Value && i > 2);
    Buffer[--i] = L'x';
    Buffer[--i] = L'0';
    Print(&Buffer[i]);
}

static void PrintDecimal(uint64_t Value)
{
    CHAR16 Buffer[21];
    int i = 20;
    Buffer[i] = 0;
    do {
        Buffer[--i] = (CHAR16)(L'0' + Value % 10);
        Value /= 10;
    } while (Value);
    Print(&Buffer[i]);
}

/* Reports a fatal error and gives control back to the firmware, which
 * shows its boot menu or tries the next boot option. Only usable before
 * ExitBootServices. */
#define FAIL(Message, Status) \
    do { Fail(Message, Status); return Status; } while (0)

static void Fail(const CHAR16 *Message, EFI_STATUS Status)
{
    Print(L"TheTaaJBoot: ");
    Print(Message);
    Print(L" (status ");
    PrintHex(Status);
    Print(L")\r\n");
    BS->Stall(5 * 1000 * 1000);   /* long enough to read it */
}

/* ---- files ------------------------------------------------------------ */

/* Reads the whole of the file at `Path` into memory from the pool. */
static EFI_STATUS ReadFile(const CHAR16 *Path, void **Buffer, UINTN *Size)
{
    EFI_GUID LoadedImageGuid = EFI_LOADED_IMAGE_PROTOCOL_GUID;
    EFI_GUID FileSystemGuid  = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
    EFI_LOADED_IMAGE_PROTOCOL *Loaded;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *FileSystem;
    EFI_FILE_PROTOCOL *Root, *File;
    EFI_STATUS Status;

    /* On the partition this loader itself came from. */
    Status = BS->HandleProtocol(Image, &LoadedImageGuid, (void **)&Loaded);
    if (EFI_ERROR(Status)) return Status;
    Status = BS->HandleProtocol(Loaded->DeviceHandle, &FileSystemGuid, (void **)&FileSystem);
    if (EFI_ERROR(Status)) return Status;
    Status = FileSystem->OpenVolume(FileSystem, &Root);
    if (EFI_ERROR(Status)) return Status;

    Status = Root->Open(Root, &File, (CHAR16 *)Path, EFI_FILE_MODE_READ, 0);
    Root->Close(Root);
    if (EFI_ERROR(Status)) return Status;

    /* The file size, by seeking to the end: simpler than GetInfo. */
    uint64_t End;
    File->SetPosition(File, ~0ULL);
    File->GetPosition(File, &End);
    File->SetPosition(File, 0);

    Status = BS->AllocatePool(EfiLoaderData, End, Buffer);
    if (!EFI_ERROR(Status)) {
        *Size = End;
        Status = File->Read(File, Size, *Buffer);
        if (!EFI_ERROR(Status) && *Size != End) Status = EFI_LOAD_ERROR;
    }
    File->Close(File);
    return Status;
}

/* ---- the boot disk (TheTaaJ K78) -------------------------------------- */

/* The whole disk this loader came from: its Block I/O, found from the
 * loader's own device path cut before its partition or boot image
 * (BootDiskWholeDiskPath), and its first two sectors, read into
 * DiskStart. Only a disk of 512-byte blocks: a CD (2048) is none, and
 * its first sectors, a hybrid image's, describe a stick. Only reads.
 * 1, or 0. Before ExitBootServices. */
static EFI_BLOCK_IO_PROTOCOL *WholeDisk;
static uint8_t DiskStart[1024] __attribute__((aligned(4096)));

static int FindWholeDisk(const uint8_t *Path)
{
    EFI_GUID BlockIoGuid = { 0x964e5b21, 0x6459, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } };
    static uint8_t Whole[1024];
    EFI_HANDLE Disk;
    if (!BootDiskWholeDiskPath(Path, 1024, Whole, sizeof Whole)) return 0;
    void *Remaining = Whole;
    if (EFI_ERROR(BS->LocateDevicePath(&BlockIoGuid, &Remaining, &Disk))) return 0;
    /* The disk itself, not a partition matched part way. */
    if (*(const uint8_t *)Remaining != 0x7F) return 0;
    if (EFI_ERROR(BS->HandleProtocol(Disk, &BlockIoGuid, (void **)&WholeDisk))) return 0;
    if (!WholeDisk->Media || !WholeDisk->Media->MediaPresent || WholeDisk->Media->LogicalPartition || WholeDisk->Media->BlockSize != 512) return 0;
    return !EFI_ERROR(WholeDisk->ReadBlocks(WholeDisk, WholeDisk->Media->MediaId, 0, sizeof DiskStart, DiskStart));
}

/* This loader's own device path, or 0. */
static const uint8_t *PathOfImage(void)
{
    EFI_GUID LoadedImageGuid = EFI_LOADED_IMAGE_PROTOCOL_GUID;
    EFI_GUID DevicePathGuid  = { 0x09576e91, 0x6d3f, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } };
    EFI_LOADED_IMAGE_PROTOCOL *Loaded;
    const uint8_t *Path;
    if (EFI_ERROR(BS->HandleProtocol(Image, &LoadedImageGuid, (void **)&Loaded))) return 0;
    if (EFI_ERROR(BS->HandleProtocol(Loaded->DeviceHandle, &DevicePathGuid, (void **)&Path))) return 0;
    return Path;
}

/* The disk this loader came from, as written on it: the firmware's
 * device path for the partition has a "hard drive" node carrying the
 * disk's MBR signature or GPT GUID (bootdisk.h). EDK2 takes a hybrid
 * image on a stick for a CD, whose node carries none: then from the
 * disk's own first two sectors, as the BIOS loader does. Its kind, or
 * TAAJ_BOOT_DISK_NONE if it was a CD or the firmware gives no path. Both
 * loaders: the PC's puts it in the TaajBoot info, AArch64's in /chosen.
 * A path is a few dozen bytes; 1 KiB bounds a broken one. */
static uint32_t BootDiskOfImage(uint8_t Id[16], uint32_t *Length)
{
    const uint8_t *Path = PathOfImage();
    uint32_t Kind = BootDiskFromDevicePath(Path, 1024, Id, Length);
    if (Kind == TAAJ_BOOT_DISK_NONE && FindWholeDisk(Path)) Kind = BootDiskFromSectors(DiskStart, DiskStart + 512, Id, Length);
    return Kind;
}

/* The boot disk's TaajFS volume id (TheTaaJ K78, usb-volid-1): the
 * whole disk found, then bootdisk.h's BootDiskVolumeIdOfDisk reading
 * through it. 1 with `Id` filled, or 0. Before ExitBootServices. */
/* One block, aligned for any IoAlign a controller asks (at most a page). */
static uint8_t VolumeBlock[512] __attribute__((aligned(4096)));

static int ReadVolumeDisk(void *Context, uint64_t Sector, uint8_t *Buffer)
{
    (void)Context;
    if (Sector > WholeDisk->Media->LastBlock) return -1;
    if (EFI_ERROR(WholeDisk->ReadBlocks(WholeDisk, WholeDisk->Media->MediaId, Sector, 512, VolumeBlock))) return -1;
    for (int i = 0; i < 512; i++) Buffer[i] = VolumeBlock[i];
    return 0;
}

static int VolumeIdOfImage(uint8_t Id[16])
{
    BootDiskCopy(Id, 0, 0);
    if (!FindWholeDisk(PathOfImage())) return 0;
    return BootDiskVolumeIdOfDisk(DiskStart, DiskStart + 512, ReadVolumeDisk, 0, Id);
}

/* The firmware's random numbers (boot-rng-1, EFI_RNG_PROTOCOL): Length
 * bytes into Out, from the firmware's default algorithm. 1 if it gave
 * them all; 0 - Out then zeroed - with no protocol (older firmware, a
 * machine with no source: OVMF without a virtio-rng device on a CPU
 * with no RDRAND) or if it failed. Called before ExitBootServices. */
static int FirmwareRandom(uint8_t *Out, UINTN Length)
{
    EFI_GUID Guid = EFI_RNG_PROTOCOL_GUID;
    EFI_RNG_PROTOCOL *Rng;
    if (!EFI_ERROR(BS->LocateProtocol(&Guid, NULL, (void **)&Rng)) && Rng
        && !EFI_ERROR(Rng->GetRNG(Rng, NULL, Length, Out)))
        return 1;
    memset(Out, 0, Length);
    return 0;
}

/* Zeroes Length bytes at At so that the compiler cannot leave the
 * writes out (a seed copied onward, then forgotten here). */
static void Forget(void *At, UINTN Length)
{
    volatile uint8_t *Byte = (volatile uint8_t *)At;
    while (Length--) *Byte++ = 0;
}

#endif /* __UEFI_COMMON_H__ */

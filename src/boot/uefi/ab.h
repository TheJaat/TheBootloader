/* ab.h - two kernels, A and B (TheTaaJ K132, journal entry NNN).
 *
 * An installed TheTaaJ keeps its kernels on the EFI system partition
 * (K134): A is \kernel\kernel.elf, B is \kernel\kernel-b.elf. Which one
 * boots is said by \kernel\boot.state, 32 bytes of text, always written
 * whole and at that size:
 *
 *     good=a try=b left=1
 *
 *   good   the kernel that last booted and was marked good: a or b
 *   try    a new kernel to be tried, or - for none
 *   left   how many more times it may be tried (0-9)
 *
 * The loader, when the default entry boots (no menu, or an entry whose
 * kernel is "default"):
 *   - a kernel to try, tries left: one is taken off - written first, so
 *     that a kernel which hangs or resets the machine is not tried for
 *     ever - and that kernel boots;
 *   - a kernel to try, none left: it was tried and never marked good.
 *     The loader forgets it (try=-) and boots the good one;
 *   - nothing to try: the good one boots.
 * The kernel is given "slot=a" or "slot=b" on its command line. Once the
 * system is up, init has `kernels` mark that slot good (good=b try=-).
 * With no boot.state, \kernel\kernel.elf boots as it always did. TheTaaJ
 * writes the same format (user/src/bin/kernels.rs). */

#ifndef TAAJ_AB_H
#define TAAJ_AB_H

/* The state's text - AbState, AbParse, AbFormat - is shared with the
 * BIOS loader (stage2/fat.c, K132's BIOS half). */
#include <abstate.h>

#define AB_STATE_PATH L"\\kernel\\boot.state"

/* Here, not in common.h with ReadFile: only the x86 loader writes a
 * file, and AArch64's (aarch64.c) builds with -Werror, which an unused
 * static function fails. */
/* Writes `Size` bytes over the start of the file at `Path`, which must
 * be there already (TheTaaJ K132: \kernel\boot.state, the A/B state,
 * always the same size - so the firmware's FAT driver rewrites its one
 * cluster in place and allocates nothing). Flushed before it returns. */
static EFI_STATUS WriteFileStart(const CHAR16 *Path, const void *Data, UINTN Size)
{
    EFI_GUID LoadedImageGuid = EFI_LOADED_IMAGE_PROTOCOL_GUID;
    EFI_GUID FileSystemGuid  = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
    EFI_LOADED_IMAGE_PROTOCOL *Loaded;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *FileSystem;
    EFI_FILE_PROTOCOL *Root, *File;
    EFI_STATUS Status;

    Status = BS->HandleProtocol(Image, &LoadedImageGuid, (void **)&Loaded);
    if (EFI_ERROR(Status)) return Status;
    Status = BS->HandleProtocol(Loaded->DeviceHandle, &FileSystemGuid, (void **)&FileSystem);
    if (EFI_ERROR(Status)) return Status;
    Status = FileSystem->OpenVolume(FileSystem, &Root);
    if (EFI_ERROR(Status)) return Status;
    Status = Root->Open(Root, &File, (CHAR16 *)Path, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0);
    Root->Close(Root);
    if (EFI_ERROR(Status)) return Status;
    File->SetPosition(File, 0);
    UINTN Written = Size;
    Status = File->Write(File, &Written, (void *)Data);
    if (!EFI_ERROR(Status) && Written != Size) Status = EFI_LOAD_ERROR;
    if (!EFI_ERROR(Status)) Status = File->Flush(File);
    File->Close(File);
    return Status;
}

static const CHAR16 *AbPath(char Slot)
{
    return Slot == 'b' ? L"\\kernel\\kernel-b.elf" : L"\\kernel\\kernel.elf";
}

#endif

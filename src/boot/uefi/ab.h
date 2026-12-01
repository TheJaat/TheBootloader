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

#define AB_STATE_PATH L"\\kernel\\boot.state"
#define AB_STATE_SIZE 32

typedef struct {
    char Good;   /* 'a' or 'b' */
    char Try;    /* 'a', 'b' or '-' */
    int  Left;   /* 0-9 */
} AbState;

/* The character after `Key` (e.g. "good=") in Text, or 0. */
static char AbField(const char *Text, UINTN Size, const char *Key)
{
    UINTN KeyLength = 0;
    while (Key[KeyLength]) KeyLength++;
    for (UINTN At = 0; At + KeyLength < Size; At++) {
        UINTN N = 0;
        while (N < KeyLength && Text[At + N] == Key[N]) N++;
        if (N == KeyLength && (At == 0 || Text[At - 1] == ' ')) return Text[At + KeyLength];
    }
    return 0;
}

/* Reads boot.state's text: 1 if it is whole and sensible. */
static int AbParse(const char *Text, UINTN Size, AbState *State)
{
    char Good = AbField(Text, Size, "good=");
    char Try = AbField(Text, Size, "try=");
    char Left = AbField(Text, Size, "left=");
    if ((Good != 'a' && Good != 'b') || (Try != 'a' && Try != 'b' && Try != '-') || Left < '0' || Left > '9')
        return 0;
    State->Good = Good;
    State->Try = Try;
    State->Left = Left - '0';
    return 1;
}

/* The state as boot.state holds it: 31 characters and a newline. */
static void AbFormat(const AbState *State, char Out[AB_STATE_SIZE])
{
    const char Pattern[] = "good=? try=? left=?";
    UINTN N = 0;
    for (; Pattern[N]; N++) Out[N] = Pattern[N];
    Out[5] = State->Good;
    Out[11] = State->Try;
    Out[18] = (char)('0' + State->Left);
    for (; N < AB_STATE_SIZE - 1; N++) Out[N] = ' ';
    Out[AB_STATE_SIZE - 1] = '\n';
}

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

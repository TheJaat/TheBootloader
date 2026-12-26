/*
 * verify.h - Secure Boot's second half, and measured boot (TheTaaJ K107).
 *
 * UEFI Secure Boot checks this loader's signature before running it;
 * nothing checks the kernel the loader then runs. So the loader does:
 * each kernel file has a detached Ed25519 signature beside it (FILE.sig,
 * "TAAJSIG1" and 64 bytes, made by TheTaaJ's tools/kernel-sign.c), and
 * the loader has the public key built in (kernel-key.h, written from the
 * build's key). Monocypher checks it - RFC 8032 Ed25519, the same code
 * TheTaaJ's crypto library calls its audited one.
 *
 * The rule: with Secure Boot on, a kernel without a good signature is not
 * booted - the chain of trust would end at the loader. With it off, the
 * kernel boots anyway, and the loader says what it found.
 *
 * Measured boot: the kernel is hashed into the TPM's PCR 9 (as Linux's
 * loaders measure what they load into 8 and 9), through the firmware's
 * TCG2 protocol, which also logs the event. A machine without a TPM is
 * said to have none and boots unmeasured. The loader reads PCR 9 back
 * and prints it, so what was measured can be checked from outside.
 */
#ifndef __VERIFY_H__
#define __VERIFY_H__

#include "monocypher.h"
#include "monocypher-ed25519.h"
#include "kernel-key.h"

#define EFI_SECURITY_VIOLATION (EFI_ERROR_BIT | 26)

/* ---- the firmware's variables -------------------------------------- */

/* The runtime services, as far as SetVariable (UEFI 2.10, 8.1): the
 * system table has them as `void *`. */
typedef struct {
    EFI_TABLE_HEADER Hdr;
    void *GetTime;
    void *SetTime;
    void *GetWakeupTime;
    void *SetWakeupTime;
    void *SetVirtualAddressMap;
    void *ConvertPointer;
    EFI_STATUS (EFIAPI *GetVariable)(CHAR16 *Name, EFI_GUID *Vendor, uint32_t *Attributes, UINTN *DataSize, void *Data);
    void *GetNextVariableName;
    /* The crash record's (K224, crashvar.h): deleted with a size of 0. */
    EFI_STATUS (EFIAPI *SetVariable)(CHAR16 *Name, EFI_GUID *Vendor, uint32_t Attributes, UINTN DataSize, void *Data);
} TAAJ_RUNTIME_SERVICES;

#define EFI_GLOBAL_VARIABLE_GUID \
    { 0x8BE4DF61, 0x93CA, 0x11D2, { 0xAA, 0x0D, 0x00, 0xE0, 0x98, 0x03, 0x2B, 0x8C } }

/* Whether the firmware enforces Secure Boot: its "SecureBoot" variable
 * is 1. Not there (firmware without Secure Boot), or anything else: off. */
static int SecureBootOn(void)
{
    TAAJ_RUNTIME_SERVICES *RT = (TAAJ_RUNTIME_SERVICES *)ST->RuntimeServices;
    EFI_GUID Global = EFI_GLOBAL_VARIABLE_GUID;
    uint8_t Value = 0;
    UINTN Size = sizeof Value;
    uint32_t Attributes;
    if (EFI_ERROR(RT->GetVariable(L"SecureBoot", &Global, &Attributes, &Size, &Value))) return 0;
    return Size == 1 && Value == 1;
}

/* ---- the kernel's signature ---------------------------------------- */

#define SIGNATURE_MAGIC "TAAJSIG1"
#define SIGNATURE_SIZE  (8 + 64)

enum { SIGNATURE_NONE, SIGNATURE_BAD, SIGNATURE_GOOD };

/* `Path` with ".sig" after it, in `Out` (`Room` characters). 0 if it
 * does not fit. */
static int SignaturePath(const CHAR16 *Path, CHAR16 *Out, UINTN Room)
{
    const CHAR16 *Suffix = L".sig";
    UINTN N = 0;
    while (Path[N]) {
        if (N + 1 >= Room) return 0;
        Out[N] = Path[N];
        N++;
    }
    for (UINTN K = 0; Suffix[K]; K++) {
        if (N + 1 >= Room) return 0;
        Out[N++] = Suffix[K];
    }
    Out[N] = 0;
    return 1;
}

/* Whether the kernel `File` (`Size` bytes, read from `Path`) has a good
 * signature beside it, by the key built in. */
static int KernelSignature(const CHAR16 *Path, const void *File, UINTN Size)
{
    CHAR16 SigPath[128];
    if (!SignaturePath(Path, SigPath, sizeof SigPath / sizeof SigPath[0])) return SIGNATURE_NONE;
    void *Sig;
    UINTN SigSize;
    if (EFI_ERROR(ReadFile(SigPath, &Sig, &SigSize))) return SIGNATURE_NONE;
    const uint8_t *Bytes = (const uint8_t *)Sig;
    int Good = SigSize == SIGNATURE_SIZE;
    for (UINTN i = 0; Good && i < 8; i++) Good = Bytes[i] == (uint8_t)SIGNATURE_MAGIC[i];
    Good = Good && crypto_ed25519_check(Bytes + 8, TaajKernelKey, (const uint8_t *)File, Size) == 0;
    BS->FreePool(Sig);
    return Good ? SIGNATURE_GOOD : SIGNATURE_BAD;
}

static void PrintHexBytes(const uint8_t *Bytes, UINTN Count)
{
    CHAR16 Text[2 * 64 + 1];
    if (Count > 64) Count = 64;
    for (UINTN i = 0; i < Count; i++) {
        Text[2 * i] = L"0123456789abcdef"[Bytes[i] >> 4];
        Text[2 * i + 1] = L"0123456789abcdef"[Bytes[i] & 0xF];
    }
    Text[2 * Count] = 0;
    Print(Text);
}

/* Says what the kernel's signature is, and whether it may be booted:
 * with Secure Boot on (`Secure`), only with a good one. */
static int KernelAllowed(const CHAR16 *Path, const void *File, UINTN Size, int Secure)
{
    int Found = KernelSignature(Path, File, Size);
    if (Found == SIGNATURE_GOOD) {
        /* The key's first 8 bytes name it: which key the build has. */
        Print(L"  kernel signature: good (Ed25519, key ");
        PrintHexBytes(TaajKernelKey, 8);
        Print(L")\r\n");
        return 1;
    }
    if (Found == SIGNATURE_NONE) {
        Print(L"  kernel signature: none (");
        Print(Path);
        Print(L".sig)");
    } else {
        Print(L"  kernel signature: does not match");
    }
    Print(Secure ? L": not booting it under Secure Boot\r\n" : L": booting it, as Secure Boot is off\r\n");
    return !Secure;
}

/* ---- measured boot ------------------------------------------------- */

#define EFI_TCG2_PROTOCOL_GUID \
    { 0x607F766C, 0x7455, 0x42BE, { 0x93, 0x0B, 0xE4, 0xD7, 0x6D, 0xB2, 0x72, 0x0F } }

/* EFI_TCG2_PROTOCOL (TCG's EFI Protocol Specification, 6.4): what this
 * loader calls, and the four before them as placeholders. */
typedef struct TAAJ_TCG2 TAAJ_TCG2;
struct TAAJ_TCG2 {
    void *GetCapability;
    void *GetEventLog;
    EFI_STATUS (EFIAPI *HashLogExtendEvent)(TAAJ_TCG2 *This, uint64_t Flags, EFI_PHYSICAL_ADDRESS Data,
                                            uint64_t Length, void *Event);
    EFI_STATUS (EFIAPI *SubmitCommand)(TAAJ_TCG2 *This, uint32_t InputSize, uint8_t *Input,
                                       uint32_t OutputSize, uint8_t *Output);
};

/* The PCR the kernel is measured into, and the event's type: EV_IPL,
 * "the code that loads the operating system". */
#define KERNEL_PCR 9
#define EV_IPL     0x0000000D

static void PutBig16(uint8_t *At, uint16_t V) { At[0] = (uint8_t)(V >> 8); At[1] = (uint8_t)V; }
static void PutBig32(uint8_t *At, uint32_t V) { PutBig16(At, (uint16_t)(V >> 16)); PutBig16(At + 2, (uint16_t)V); }

/* What PCR 9 is extended with, in the kernel's place, when the firmware
 * would not measure the kernel (j102-kernel-1, second review): its
 * SHA-256, without the NUL. A PCR 9 left at zero is what a start no
 * loader measured has - every BIOS start, whatever kernel it runs - and
 * keyd must never take a start whose kernel is unknown for one; this
 * value is no kernel's measurement, and keyd (tpm2::UNMEASURED_TEXT, the
 * same text) seals nothing to it either. */
static const char UnmeasuredText[] = "TheTaaJ kernel not measured";

/* An EFI_TCG2_EVENT for PCR 9, EV_IPL, its text `Text` (NUL included),
 * built in `Event` (room for `Room` bytes): its size, or 0 if too long. */
static uint32_t Pcr9Event(uint8_t *Event, uint32_t Room, const char *Text, uint32_t TextSize)
{
    /* Packed: its size, a header (its size 14, version 1, the PCR, the
     * type), then the event's text - what the log says. */
    uint32_t Size = 4 + 14 + TextSize;
    if (Size > Room)
        return 0;
    uint32_t Words[] = { Size, 14 };
    memcpy(Event, &Words[0], 4);
    memcpy(Event + 4, &Words[1], 4);
    uint16_t Version = 1;
    memcpy(Event + 8, &Version, 2);
    uint32_t Pcr = KERNEL_PCR, Type = EV_IPL;
    memcpy(Event + 10, &Pcr, 4);
    memcpy(Event + 14, &Type, 4);
    memcpy(Event + 18, Text, TextSize);
    return Size;
}

/* Measures the kernel (`File`, `Size` bytes) into PCR 9, then reads the
 * PCR back and says what it is. A failure is said, never fatal: the
 * measurement is for whoever later asks the TPM, not a check made here -
 * but PCR 9 is then extended with UnmeasuredText, so that it is not the
 * zero of a start nothing measured. */
static void MeasureKernel(const void *File, UINTN Size)
{
    EFI_GUID Guid = EFI_TCG2_PROTOCOL_GUID;
    TAAJ_TCG2 *Tcg2;
    if (EFI_ERROR(BS->LocateProtocol(&Guid, NULL, (void **)&Tcg2))) {
        Print(L"  no TPM: the kernel is not measured\r\n");
        return;
    }

    static const char Text[] = "TheTaaJ kernel";
    static uint8_t Event[4 + 14 + sizeof UnmeasuredText];
    Pcr9Event(Event, sizeof Event, Text, sizeof Text);
    EFI_STATUS Status = Tcg2->HashLogExtendEvent(Tcg2, 0, (EFI_PHYSICAL_ADDRESS)(uintptr_t)File, Size, Event);
    /* EFI_VOLUME_FULL: the event log is full, but the PCR was extended
     * (the TCG EFI protocol's HashLogExtendEvent: the extend done, the
     * event not logged) - the kernel is measured; the text
     * extended on top would make PCR 9 no kernel's at all (TheTaaJ
     * j102-kernel-1, third review). */
    if (Status == EFI_VOLUME_FULL) {
        Print(L"  the TPM's event log is full: the kernel is measured, not logged\r\n");
    } else if (EFI_ERROR(Status)) {
        Print(L"  the TPM did not measure the kernel (status ");
        PrintHex(Status);
        Print(L")\r\n");
        /* The text measured instead, logged as itself. */
        Pcr9Event(Event, sizeof Event, UnmeasuredText, sizeof UnmeasuredText);
        Status = Tcg2->HashLogExtendEvent(Tcg2, 0, (EFI_PHYSICAL_ADDRESS)(uintptr_t)UnmeasuredText,
                                          sizeof UnmeasuredText - 1, Event);
        if (EFI_ERROR(Status)) {
            Print(L"  nor the text that says so (status ");
            PrintHex(Status);
            Print(L"): PCR 9 may be zero - the system seals no key to it\r\n");
        } else {
            Print(L"  PCR 9 extended with \"TheTaaJ kernel not measured\": no kernel's measurement\r\n");
        }
        return;
    }

    /* TPM2_PCR_Read (TPM 2.0 Part 3, 22.4), big-endian: no sessions,
     * one selection - SHA-256, three bytes of bits, PCR 9's set. */
    uint8_t Command[20], Answer[64];
    PutBig16(Command, 0x8001);           /* TPM_ST_NO_SESSIONS */
    PutBig32(Command + 2, sizeof Command);
    PutBig32(Command + 6, 0x0000017E);   /* TPM_CC_PCR_Read */
    PutBig32(Command + 10, 1);           /* one selection */
    PutBig16(Command + 14, 0x000B);      /* TPM_ALG_SHA256 */
    Command[16] = 3;
    Command[17] = Command[18] = Command[19] = 0;
    Command[17 + KERNEL_PCR / 8] = (uint8_t)(1 << (KERNEL_PCR % 8));
    memset(Answer, 0, sizeof Answer);
    Status = Tcg2->SubmitCommand(Tcg2, sizeof Command, Command, sizeof Answer, Answer);
    /* The answer: tag, size, code (0: success), the update counter, the
     * selection again (4 + 6), the digest count, then one digest - its
     * size, 32, and its bytes, from byte 30. */
    uint32_t Code = (uint32_t)Answer[6] << 24 | (uint32_t)Answer[7] << 16 | (uint32_t)Answer[8] << 8 | Answer[9];
    if (EFI_ERROR(Status) || Code != 0 || Answer[28] != 0 || Answer[29] != 32) {
        Print(L"  measured the kernel into the TPM's PCR 9; it could not be read back\r\n");
        return;
    }
    Print(L"  measured the kernel into the TPM: PCR 9 is ");
    PrintHexBytes(Answer + 30, 32);
    Print(L"\r\n");
}

#endif

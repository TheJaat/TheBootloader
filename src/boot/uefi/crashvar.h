/* crashvar.h - the last boot's crash record taken from its UEFI variable
 * (TheTaaJ K224, journal entry NNN): both UEFI loaders' part. The
 * record's layout and checks are crashrec.h's; this reads the variable,
 * checks it, and deletes it, so that each crash is handed on once.
 *
 * Needs verify.h (the runtime services) and common.h (Print). */

#ifndef TAAJ_CRASHVAR_H
#define TAAJ_CRASHVAR_H

#include "crashrec.h"

/* (LineHas is shared by both loaders: here, since both include this.) */

/* Whether WORD is one of LINE's space-separated words. */
static int LineHas(const char *Line, const char *Word)
{
    for (const char *P = Line; *P; ) {
        while (*P == ' ') P++;
        const char *W = Word;
        const char *Q = P;
        while (*W && *Q == *W) { Q++; W++; }
        if (!*W && (*Q == ' ' || !*Q)) return 1;
        while (*P && *P != ' ') P++;
    }
    return 0;
}

#define CRASH_ATTRIBUTES 0x7  /* non-volatile, boot service, runtime */

/* The record, if there was a good one: CrashTake's result. */
static uint8_t CrashBody[CRASH_RECORD_MAX];

/* Reads "TaajCrash", deletes it, and returns the size of the record now
 * in CrashBody - or 0 if there was none, or it was not a whole record
 * (said on the console either way, as the loader's other steps are). */
static uint32_t CrashTake(void)
{
    TAAJ_RUNTIME_SERVICES *RT = (TAAJ_RUNTIME_SERVICES *)ST->RuntimeServices;
    EFI_GUID Vendor = CRASH_RECORD_GUID;
    UINTN Size = sizeof CrashBody;
    uint32_t Attributes = 0;
    EFI_STATUS Status = RT->GetVariable(CRASH_RECORD_NAME, &Vendor, &Attributes, &Size, CrashBody);
    if (Status == EFI_NOT_FOUND) return 0;
    /* Read or not (too big: EFI_BUFFER_TOO_SMALL), it goes: a bad one
     * must not be met at every boot. */
    if (EFI_ERROR(RT->SetVariable(CRASH_RECORD_NAME, &Vendor, CRASH_ATTRIBUTES, 0, NULL)))
        Print(L"  the last boot's crash record: cannot delete it\r\n");
    if (EFI_ERROR(Status)) {
        Print(L"  the last boot's crash record: unreadable, deleted\r\n");
        return 0;
    }
    int Why = CrashRecordCheck(CrashBody, (uint32_t)Size);
    if (Why != CRASH_OK) {
        Print(L"  the last boot's crash record: not a whole one (");
        PrintDecimal((uint64_t)Why);
        Print(L"), deleted\r\n");
        return 0;
    }
    Print(L"  the last boot's crash record: ");
    PrintDecimal(Size);
    Print(L" bytes, handed to the kernel and deleted\r\n");
    return (uint32_t)Size;
}

/* Test only (`crashrec=plant` on the command line; crashrec-test.sh):
 * writes a record as the kernel's half would, for the next boot to
 * find - so that the boot test needs no crash of its own. */
static void CrashPlant(void)
{
    static const char Text[] = "KERNEL PANIC: planted by crashrec=plant (crash-rec-1's test)";
    static uint8_t Planted[CRASH_RECORD_MAX];
    uint32_t Size = CrashRecordMake(Planted, (const uint8_t *)Text, sizeof Text - 1, 42);
    TAAJ_RUNTIME_SERVICES *RT = (TAAJ_RUNTIME_SERVICES *)ST->RuntimeServices;
    EFI_GUID Vendor = CRASH_RECORD_GUID;
    if (EFI_ERROR(RT->SetVariable(CRASH_RECORD_NAME, &Vendor, CRASH_ATTRIBUTES, Size, Planted)))
        Print(L"  crashrec=plant: cannot write the variable\r\n");
    else
        Print(L"  crashrec=plant: a crash record written for the next boot\r\n");
}

#endif /* TAAJ_CRASHVAR_H */

/* menu.h - the boot menu (TheTaaJ K133, journal entry NNN).
 *
 * If the ESP holds \kernel\menu.cfg, the loader lists its entries and
 * waits: a number key boots that entry, Enter the first, and after
 * `timeout` seconds with no key the first boots by itself. Any other
 * key stops the countdown. Each entry names a kernel file and the
 * command line it is given - "recovery", say. With no menu.cfg the
 * loader boots \kernel\kernel.elf at once, as it always did.
 *
 *     # comments
 *     timeout 3
 *     entry TheTaaJ | \kernel\kernel.elf |
 *     entry Recovery | \kernel\kernel.elf | recovery
 *
 * A line is at most 255 bytes; names over 47 bytes, paths over 95 and
 * command lines over 127 are cut. At most MENU_ENTRIES entries. */

#ifndef TAAJ_MENU_H
#define TAAJ_MENU_H

#define MENU_PATH    L"\\kernel\\menu.cfg"
#define MENU_ENTRIES 9

typedef struct {
    uint16_t ScanCode;
    CHAR16   UnicodeChar;
} EFI_INPUT_KEY;

typedef struct _EFI_SIMPLE_TEXT_INPUT_PROTOCOL EFI_SIMPLE_TEXT_INPUT_PROTOCOL;
struct _EFI_SIMPLE_TEXT_INPUT_PROTOCOL {
    void *Reset;
    EFI_STATUS (EFIAPI *ReadKeyStroke)(EFI_SIMPLE_TEXT_INPUT_PROTOCOL *This, EFI_INPUT_KEY *Key);
    void *WaitForKey;
};

typedef struct {
    char   Name[48];
    CHAR16 Path[96];
    char   CommandLine[128];
} MenuEntry;

/* Copies the field [From, To) without the spaces around it, cut to
 * Size - 1 bytes, zero-ended. */
static void MenuField(const char *From, const char *To, char *Out, UINTN Size)
{
    while (From < To && (*From == ' ' || *From == '\t')) From++;
    while (To > From && (To[-1] == ' ' || To[-1] == '\t' || To[-1] == '\r')) To--;
    UINTN N = 0;
    while (From < To && N + 1 < Size) Out[N++] = *From++;
    Out[N] = 0;
}

/* Reads menu.cfg's text: its entries (how many) and its timeout. */
static int MenuParse(const char *Text, UINTN Size, MenuEntry *Entries, int *Timeout)
{
    int Count = 0;
    const char *End = Text + Size;
    for (const char *Line = Text; Line < End; ) {
        const char *Stop = Line;
        while (Stop < End && *Stop != '\n') Stop++;
        char Buffer[256];
        MenuField(Line, Stop, Buffer, sizeof Buffer);
        Line = Stop + 1;
        if (Buffer[0] == '#' || Buffer[0] == 0) continue;
        if (Buffer[0] == 't' && Buffer[1] == 'i' && Buffer[2] == 'm' && Buffer[3] == 'e'
            && Buffer[4] == 'o' && Buffer[5] == 'u' && Buffer[6] == 't' && Buffer[7] == ' ') {
            int Seconds = 0;
            for (const char *P = Buffer + 8; *P >= '0' && *P <= '9'; P++) Seconds = Seconds * 10 + (*P - '0');
            *Timeout = Seconds > 60 ? 60 : Seconds;
            continue;
        }
        if (!(Buffer[0] == 'e' && Buffer[1] == 'n' && Buffer[2] == 't' && Buffer[3] == 'r'
              && Buffer[4] == 'y' && Buffer[5] == ' ') || Count == MENU_ENTRIES) continue;
        /* NAME | PATH | COMMAND LINE */
        const char *A = Buffer + 6, *Bar1 = A;
        while (*Bar1 && *Bar1 != '|') Bar1++;
        if (!*Bar1) continue;
        const char *Bar2 = Bar1 + 1;
        while (*Bar2 && *Bar2 != '|') Bar2++;
        const char *LineEnd = Bar2;
        while (*LineEnd) LineEnd++;
        MenuEntry *E = &Entries[Count];
        char Path[96];
        MenuField(A, Bar1, E->Name, sizeof E->Name);
        MenuField(Bar1 + 1, Bar2, Path, sizeof Path);
        MenuField(*Bar2 ? Bar2 + 1 : Bar2, LineEnd, E->CommandLine, sizeof E->CommandLine);
        if (Path[0] == 0) continue;
        UINTN N = 0;
        for (; Path[N]; N++) E->Path[N] = (CHAR16)(unsigned char)Path[N];
        E->Path[N] = 0;
        Count++;
    }
    return Count;
}

static void PrintAscii(const char *Text)
{
    CHAR16 Wide[130];
    UINTN N = 0;
    while (Text[N] && N + 1 < sizeof Wide / sizeof Wide[0]) {
        Wide[N] = (CHAR16)(unsigned char)Text[N];
        N++;
    }
    Wide[N] = 0;
    Print(Wide);
}

/* Lists the entries and waits for a choice: its index. */
static int MenuChoose(const MenuEntry *Entries, int Count, int Timeout)
{
    EFI_SIMPLE_TEXT_INPUT_PROTOCOL *In = (EFI_SIMPLE_TEXT_INPUT_PROTOCOL *)ST->ConIn;
    Print(L"\r\n");
    for (int N = 0; N < Count; N++) {
        CHAR16 Number[] = { (CHAR16)(L'1' + N), L'.', L' ', 0 };
        Print(L"  ");
        Print(Number);
        PrintAscii(Entries[N].Name);
        if (Entries[N].CommandLine[0]) {
            Print(L" (");
            PrintAscii(Entries[N].CommandLine);
            Print(L")");
        }
        Print(L"\r\n");
    }
    Print(L"Choose 1-");
    CHAR16 Last[] = { (CHAR16)(L'0' + Count), 0 };
    Print(Last);
    Print(L", Enter for 1; 1 boots in ");
    PrintDecimal((uint64_t)Timeout);
    Print(L" s\r\n");
    /* Tenths of a second; -1: a key stopped the countdown. */
    int Left = Timeout * 10;
    for (;;) {
        EFI_INPUT_KEY Key;
        if (In && !EFI_ERROR(In->ReadKeyStroke(In, &Key))) {
            CHAR16 C = Key.UnicodeChar;
            if (C >= L'1' && C < (CHAR16)(L'1' + Count)) return (int)(C - L'1');
            if (C == L'\r' || C == L'\n') return 0;
            Left = -1;
            continue;
        }
        if (Left == 0) return 0;
        if (Left > 0) Left--;
        BS->Stall(100000);
    }
}

#endif

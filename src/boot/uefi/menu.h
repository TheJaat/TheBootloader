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
 * command lines over 127 are cut. At most MENU_ENTRIES entries.
 *
 * The kernel "default" is the one A/B picks (K132, ab.h): the good
 * kernel, or the one being tried - \kernel\kernel.elf with no
 * boot.state.
 *
 * "e" at the menu edits an entry's command line before it boots (K133):
 * the entry's number, then the line - with a cursor (menu-edit-1):
 * typed keys go in at it, Backspace and Delete take the character before
 * and under it, Left/Right/Home/End (and Ctrl+A/Ctrl+E) move it; Ctrl+U
 * deletes to the start, Ctrl+K to the end, Ctrl+W the word before the
 * cursor, Escape gives back the line as it was (menu-edit-2); Enter
 * boots it. Nothing is saved: the next boot has the file's line again. */

#ifndef TAAJ_MENU_H
#define TAAJ_MENU_H

#include "lineedit.h"
#include "masktoken.h"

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

/* A key, waiting for one. */
static EFI_INPUT_KEY MenuKey(EFI_SIMPLE_TEXT_INPUT_PROTOCOL *In)
{
    EFI_INPUT_KEY Key;
    while (!In || EFI_ERROR(In->ReadKeyStroke(In, &Key))) BS->Stall(10000);
    return Key;
}

/* The edited line's field on the screen (menu-edit-1): after the
 * prompt, to the next-to-last column of an 80-column console - mode 0,
 * which every UEFI console has. The last column is left alone: writing
 * there wraps the cursor to the next line on some consoles. */
#define MENU_PROMPT      L"  command line: "
#define MENU_PROMPT_SIZE 16
#define MENU_FIELD       (80 - MENU_PROMPT_SIZE - 1)

/* EFI's scan codes for the keys that move the cursor (UEFI 2.10, table
 * 12.3: EFI_INPUT_KEY.ScanCode when UnicodeChar is 0). */
#define SCAN_RIGHT  0x03
#define SCAN_LEFT   0x04
#define SCAN_HOME   0x05
#define SCAN_END    0x06
#define SCAN_DELETE 0x08
#define SCAN_ESC    0x17

/* Ctrl+letter (menu-edit-2). EFI_INPUT_KEY has no shift state, and the
 * spec's supported control characters (12.3, Simple Text Input) are
 * only NUL, BS, TAB, LF and CR; but EDK2's keyboard drivers (PS/2 KeyboardDxe, USB
 * UsbKbDxe) hand Ctrl+a..z to ReadKeyStroke as UnicodeChar 0x01..0x1A,
 * and its serial TerminalDxe passes the terminal's own byte, which is
 * the same. So Ctrl+U is 0x15 there, Ctrl+W 0x17 - not to be mistaken
 * for SCAN_ESC, which is a ScanCode with UnicodeChar 0. A firmware that
 * drops Ctrl combinations just leaves these keys doing nothing; Home,
 * End and Escape still work. */
#define CTRL_A 0x01
#define CTRL_E 0x05
#define CTRL_K 0x0B
#define CTRL_U 0x15
#define CTRL_W 0x17
/* ESC as a character: what a terminal sends; EDK2's TerminalDxe turns
 * it into SCAN_ESC after a pause, other firmware may not. */
#define CHAR_ESC 0x1B

/* The keys, shown above the line when editing begins (menu-edit-2):
 * 79 columns at most - the last column left alone, as for MENU_FIELD.
 * Left/Right/Home/End, Backspace and Delete do what they say. */
#define MENU_EDIT_HELP L"  Enter boots, Esc undoes all, Ctrl+A/E home/end, Ctrl+U/K/W del start/end/word"

/* Draws the line through its window, then puts the console's cursor on
 * the editor's: back from the field's end with backspaces, which UEFI's
 * OutputString takes as "one column left", erasing nothing - so no
 * SetCursorPosition (and no QueryMode) is needed, and a serial console
 * sees plain \r and \b. */
static void MenuDrawLine(LineEdit *L)
{
    LineWindow(L, MENU_FIELD);
    CHAR16 Wide[MENU_FIELD + 1];
    uint32_t Shown = LineShown(L, MENU_FIELD), N = 0;
    for (; N < Shown; N++) Wide[N] = (CHAR16)(unsigned char)L->Text[L->Start + N];
    for (; N < MENU_FIELD; N++) Wide[N] = L' ';
    Wide[N] = 0;
    Print(L"\r" MENU_PROMPT);
    Print(Wide);
    CHAR16 Back[MENU_FIELD + 1];
    uint32_t Steps = MENU_FIELD - (L->Cursor - L->Start);
    for (N = 0; N < Steps; N++) Back[N] = L'\b';
    Back[N] = 0;
    Print(Back);
}

/* Edits an entry's command line (K133; a cursor since menu-edit-1):
 * printable keys go in at the cursor, Backspace takes the character
 * before it and Delete the one under it, Left/Right/Home/End move it,
 * Enter ends; since menu-edit-2 Ctrl+A/E move it too, Ctrl+U/K/W
 * delete to the start, to the end and the word before it, and Escape
 * gives back the line as it was. lineedit.h does the editing; this
 * reads keys and draws. */
static void MenuEdit(EFI_SIMPLE_TEXT_INPUT_PROTOCOL *In, MenuEntry *E)
{
    LineEdit L;
    char Saved[sizeof E->CommandLine];
    LineBegin(&L, E->CommandLine, sizeof E->CommandLine);
    LineSave(&L, Saved);
    Print(MENU_EDIT_HELP L"\r\n");
    /* The cursor seen where it is (EnableCursor is in efi.h untyped, as
     * the loader used none of it before): a console that cannot show
     * one answers Unsupported, and the line is still right. */
    EFI_STATUS (EFIAPI *EnableCursor)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *, uint8_t) =
        (EFI_STATUS (EFIAPI *)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *, uint8_t))ST->ConOut->EnableCursor;
    if (EnableCursor) EnableCursor(ST->ConOut, 1);
    MenuDrawLine(&L);
    for (;;) {
        EFI_INPUT_KEY Key = MenuKey(In);
        CHAR16 C = Key.UnicodeChar;
        if (C == L'\r' || C == L'\n') break;
        int Changed = 1;
        if (C == 8) Changed = LineBackspace(&L);
        else if (C >= 0x20 && C < 0x7F) Changed = LineInsert(&L, (char)C);
        else if (C == 0 && Key.ScanCode == SCAN_LEFT) LineLeft(&L);
        else if (C == 0 && Key.ScanCode == SCAN_RIGHT) LineRight(&L);
        else if (C == 0 && Key.ScanCode == SCAN_HOME) LineHome(&L);
        else if (C == 0 && Key.ScanCode == SCAN_END) LineEnd(&L);
        else if (C == 0 && Key.ScanCode == SCAN_DELETE) Changed = LineDelete(&L);
        else if ((C == 0 && Key.ScanCode == SCAN_ESC) || C == CHAR_ESC) Changed = LineRevert(&L);
        else if (C == CTRL_A) LineHome(&L);
        else if (C == CTRL_E) LineEnd(&L);
        else if (C == CTRL_U) Changed = LineKillStart(&L);
        else if (C == CTRL_K) Changed = LineKillEnd(&L);
        else if (C == CTRL_W) Changed = LineKillWord(&L);
        else Changed = 0;
        if (Changed) MenuDrawLine(&L);
    }
    if (EnableCursor) EnableCursor(ST->ConOut, 0);
    Print(L"\r\n");
}

/* Lists the entries and waits for a choice: its index. */
static int MenuChoose(MenuEntry *Entries, int Count, int Timeout)
{
    EFI_SIMPLE_TEXT_INPUT_PROTOCOL *In = (EFI_SIMPLE_TEXT_INPUT_PROTOCOL *)ST->ConIn;
    Print(L"\r\n");
    for (int N = 0; N < Count; N++) {
        CHAR16 Number[] = { (CHAR16)(L'1' + N), L'.', L' ', 0 };
        Print(L"  ");
        Print(Number);
        PrintAscii(Entries[N].Name);
        if (Entries[N].CommandLine[0]) {
            /* A token's value hidden (masktoken.h, k225-rest-2). */
            char Shown[sizeof Entries[N].CommandLine];
            MaskToken(Entries[N].CommandLine, Shown, sizeof Shown);
            Print(L" (");
            PrintAscii(Shown);
            Print(L")");
        }
        Print(L"\r\n");
    }
    Print(L"Choose 1-");
    CHAR16 Last[] = { (CHAR16)(L'0' + Count), 0 };
    Print(Last);
    Print(L", Enter for 1, e to edit one; 1 boots in ");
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
            if (C == L'e') {
                Print(L"Edit which? 1-");
                Print(Last);
                Print(L"\r\n");
                for (;;) {
                    CHAR16 Which = MenuKey(In).UnicodeChar;
                    if (Which >= L'1' && Which < (CHAR16)(L'1' + Count)) {
                        MenuEdit(In, &Entries[Which - L'1']);
                        return (int)(Which - L'1');
                    }
                }
            }
            Left = -1;
            continue;
        }
        if (Left == 0) return 0;
        if (Left > 0) Left--;
        BS->Stall(100000);
    }
}

#endif

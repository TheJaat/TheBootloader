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
 * The file is ASCII (k133-k106-2): a tab is read as a space, and every
 * other byte outside 0x20-0x7E - control bytes, DEL, UTF-8 - becomes
 * '?' before anything draws or uses it. So a kernel path with a
 * non-ASCII name cannot be written in menu.cfg.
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
 * boots it. Nothing is saved: the next boot has the file's line again.
 *
 * The console's width (k133-k106-1): the field and the menu's lines are
 * laid out by the columns the console's mode has (QueryMode), not 80 -
 * lines wrapped at their words, the field to the next-to-last column.
 * `columns N` in menu.cfg asks for a text mode N columns wide (SetMode
 * to the first of the console's modes that is): the BIOS loader reads
 * the same line (40 or 80 there). With none, or no such mode, the
 * console's mode is kept. The editing and its keys are lineedit.h's,
 * shared with the BIOS loader's menu. */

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
 * Size - 1 bytes, zero-ended. A tab in it becomes a space, and any
 * other byte that is not printable ASCII '?' (k133-k106-2): the names
 * and lines are drawn on the console as they are - OVMF's serial
 * console passes an Escape on to the terminal. As bootmenu.h's
 * BootMenuField. */
static void MenuField(const char *From, const char *To, char *Out, UINTN Size)
{
    while (From < To && (*From == ' ' || *From == '\t')) From++;
    while (To > From && (To[-1] == ' ' || To[-1] == '\t' || To[-1] == '\r')) To--;
    UINTN N = 0;
    while (From < To && N + 1 < Size) {
        unsigned char C = (unsigned char)*From++;
        Out[N++] = C == '\t' ? ' ' : C < 0x20 || C > 0x7E ? '?' : (char)C;
    }
    Out[N] = 0;
}

/* A setting's number: after Word and one space or more ("columns  40"
 * too, k133-k106-2), or 0 if Text is not Word and its value. */
static const char *MenuSetting(const char *Text, const char *Word)
{
    while (*Word) {
        if (*Text++ != *Word++) return 0;
    }
    if (*Text != ' ') return 0;
    while (*Text == ' ') Text++;
    return Text;
}

/* Reads menu.cfg's text: its entries (how many), its timeout and the
 * console's columns it asks for (each left as it was if the file names
 * none; columns 0 to 255). */
static int MenuParse(const char *Text, UINTN Size, MenuEntry *Entries, int *Timeout, int *Columns)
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
        const char *Value;
        if ((Value = MenuSetting(Buffer, "timeout"))) {
            int Seconds = 0;
            for (const char *P = Value; *P >= '0' && *P <= '9' && Seconds <= 60; P++) Seconds = Seconds * 10 + (*P - '0');
            *Timeout = Seconds > 60 ? 60 : Seconds;
            continue;
        }
        if ((Value = MenuSetting(Buffer, "columns"))) {
            int Wanted = 0;
            for (const char *P = Value; *P >= '0' && *P <= '9' && Wanted < 256; P++) Wanted = Wanted * 10 + (*P - '0');
            *Columns = Wanted > 255 ? 0 : Wanted;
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
 * the same - lineedit.h's LINE_CTRL_*. So Ctrl+U is 0x15 there, Ctrl+W
 * 0x17 - not to be mistaken for SCAN_ESC, which is a ScanCode with
 * UnicodeChar 0. A firmware that drops Ctrl combinations just leaves
 * these keys doing nothing; Home, End and Escape still work. ESC as a
 * character (0x1B) is what a terminal sends; EDK2's TerminalDxe turns it
 * into SCAN_ESC after a pause, other firmware may not: LineKey takes
 * both. */

/* A key as lineedit.h's LineKey takes it: the character, or for a key
 * with none its LINE_KEY_* (0 for one the editor has no use for). */
static int MenuLineKey(EFI_INPUT_KEY Key)
{
    if (Key.UnicodeChar) return Key.UnicodeChar < 0x100 ? (int)Key.UnicodeChar : 0;
    switch (Key.ScanCode) {
    case SCAN_LEFT:   return LINE_KEY_LEFT;
    case SCAN_RIGHT:  return LINE_KEY_RIGHT;
    case SCAN_HOME:   return LINE_KEY_HOME;
    case SCAN_END:    return LINE_KEY_END;
    case SCAN_DELETE: return LINE_KEY_DELETE;
    case SCAN_ESC:    return LINE_KEY_ESC;
    }
    return 0;
}

/* The console's text modes (UEFI 2.10, 12.4), typed here as efi.h
 * leaves them untyped: QueryMode, SetMode and the mode's numbers. */
typedef struct {
    int32_t MaxMode;
    int32_t Mode;
    int32_t Attribute;
    int32_t CursorColumn;
    int32_t CursorRow;
    uint8_t CursorVisible;
} MENU_TEXT_MODE;
typedef EFI_STATUS (EFIAPI *MENU_QUERY_MODE)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *, UINTN, UINTN *, UINTN *);
typedef EFI_STATUS (EFIAPI *MENU_SET_MODE)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *, UINTN);

/* The console's columns in its mode now; 80 - mode 0's, which every
 * UEFI console has - if it cannot say. */
static uint32_t MenuColumns(void)
{
    MENU_TEXT_MODE *Mode = (MENU_TEXT_MODE *)ST->ConOut->Mode;
    MENU_QUERY_MODE QueryMode = (MENU_QUERY_MODE)ST->ConOut->QueryMode;
    UINTN Columns = 0, Rows = 0;
    if (!Mode || !QueryMode || EFI_ERROR(QueryMode(ST->ConOut, (UINTN)Mode->Mode, &Columns, &Rows))
        || Columns < 8 || Columns > 1024) return 80;
    return (uint32_t)Columns;
}

/* What `columns N` changed, to be put back after the menu
 * (k133-k106-2): the console's text mode, and the graphics mode under
 * it - a graphics console (OVMF's) may set its GOP to another
 * resolution for a text mode of another size, and the kernel is to be
 * given the screen the firmware chose (main.c's FindFramebuffer, after
 * the menu, takes the GOP's mode as it finds it). */
typedef struct {
    int32_t TextMode;                    /* -1: the text mode not changed */
    EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop;   /* 0: no GOP */
    uint32_t GopMode;
} MenuScreen;

/* menu.cfg's `columns N`: the console set to the first of its modes N
 * columns wide, if it has one; else, or if it is already, left. Was:
 * what to put back (MenuPutBack). */
static void MenuSetColumns(int Wanted, MenuScreen *Was)
{
    MENU_TEXT_MODE *Mode = (MENU_TEXT_MODE *)ST->ConOut->Mode;
    MENU_QUERY_MODE QueryMode = (MENU_QUERY_MODE)ST->ConOut->QueryMode;
    MENU_SET_MODE SetMode = (MENU_SET_MODE)ST->ConOut->SetMode;
    Was->TextMode = -1;
    Was->Gop = 0;
    Was->GopMode = 0;
    if (Wanted <= 0 || !Mode || !QueryMode || !SetMode || MenuColumns() == (uint32_t)Wanted) return;
    EFI_GUID GopGuid = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;
    EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop = 0;
    if (!EFI_ERROR(BS->LocateProtocol(&GopGuid, 0, (void **)&Gop)) && Gop && Gop->Mode) {
        Was->Gop = Gop;
        Was->GopMode = Gop->Mode->Mode;
    }
    int32_t Before = Mode->Mode;
    for (int32_t N = 0; N < Mode->MaxMode; N++) {
        UINTN Columns = 0, Rows = 0;
        if (EFI_ERROR(QueryMode(ST->ConOut, (UINTN)N, &Columns, &Rows)) || Columns != (UINTN)Wanted) continue;
        if (!EFI_ERROR(SetMode(ST->ConOut, (UINTN)N))) {
            Was->TextMode = Before;
            return;
        }
    }
    Print(L"  no console mode ");
    PrintDecimal((uint64_t)Wanted);
    Print(L" columns wide: the console's kept\r\n");
}

/* After the menu: the text mode MenuSetColumns changed set back, and
 * the GOP's mode, if that changed with it and the text mode's own
 * setting did not put it back - tried even if the text mode was not.
 * Said on the console, so a test sees it: "put back: N columns" only
 * when the text mode really was. */
static void MenuPutBack(const MenuScreen *Was)
{
    if (Was->TextMode < 0) return;
    MENU_SET_MODE SetMode = (MENU_SET_MODE)ST->ConOut->SetMode;
    int TextBack = !EFI_ERROR(SetMode(ST->ConOut, (UINTN)Was->TextMode));
    if (!TextBack) Print(L"  the console's mode could not be put back\r\n");
    EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop = Was->Gop;
    if (Gop && Gop->Mode && Gop->Mode->Mode != Was->GopMode) {
        if (EFI_ERROR(Gop->SetMode(Gop, Was->GopMode))) {
            Print(L"  the screen's mode could not be put back\r\n");
        } else {
            Print(L"  the screen's mode put back\r\n");
        }
    }
    if (!TextBack) return;
    Print(L"  the console's mode put back: ");
    PrintDecimal((uint64_t)MenuColumns());
    Print(L" columns\r\n");
}

/* lineedit.h's pieces said on the console: '\n' as "\r\n". */
static void MenuSay(void *Context, const char *Text)
{
    (void)Context;
    CHAR16 Wide[80];
    UINTN N = 0;
    for (; *Text; Text++) {
        if (N + 3 > sizeof Wide / sizeof Wide[0]) {
            Wide[N] = 0;
            Print(Wide);
            N = 0;
        }
        if (*Text == '\n') Wide[N++] = L'\r';
        Wide[N++] = (CHAR16)(unsigned char)*Text;
    }
    Wide[N] = 0;
    Print(Wide);
}

/* Edits an entry's command line (K133; a cursor since menu-edit-1, the
 * readline keys and Escape since menu-edit-2): lineedit.h's LineKey
 * does what each key does, LineDraw draws the line - in a field as wide
 * as the console allows (k133-k106-1) - and the help is wrapped to the
 * console's width; this reads the keys. */
static void MenuEdit(EFI_SIMPLE_TEXT_INPUT_PROTOCOL *In, MenuEntry *E)
{
    LineEdit L;
    char Saved[sizeof E->CommandLine];
    uint32_t Columns = MenuColumns(), Field = LineFieldWidth(Columns);
    LineBegin(&L, E->CommandLine, sizeof E->CommandLine);
    LineSave(&L, Saved);
    LineSayWrapped(LINE_EDIT_HELP, Columns, 2, MenuSay, 0);
    /* The cursor seen where it is (EnableCursor is in efi.h untyped, as
     * the loader used none of it before): a console that cannot show
     * one answers Unsupported, and the line is still right. */
    EFI_STATUS (EFIAPI *EnableCursor)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *, uint8_t) =
        (EFI_STATUS (EFIAPI *)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *, uint8_t))ST->ConOut->EnableCursor;
    if (EnableCursor) EnableCursor(ST->ConOut, 1);
    LineDraw(&L, Field, MenuSay, 0);
    for (;;) {
        int Changed = LineKey(&L, MenuLineKey(MenuKey(In)));
        if (Changed == LINE_DONE) break;
        if (Changed) LineDraw(&L, Field, MenuSay, 0);
    }
    if (EnableCursor) EnableCursor(ST->ConOut, 0);
    Print(L"\r\n");
}

/* Appends Text to Out (Size bytes, N used), cut to fit, zero-ended. */
static UINTN MenuAppend(char *Out, UINTN Size, UINTN N, const char *Text)
{
    while (*Text && N + 1 < Size) Out[N++] = *Text++;
    Out[N] = 0;
    return N;
}

/* An entry's line as listed: "  1. Name (its command line)". */
static void MenuEntryLine(const MenuEntry *E, int Index, char *Out, UINTN Size)
{
    char Number[] = { ' ', ' ', (char)('1' + Index), '.', ' ', 0 };
    UINTN N = MenuAppend(Out, Size, 0, Number);
    N = MenuAppend(Out, Size, N, E->Name);
    if (E->CommandLine[0]) {
        /* A token's value hidden (masktoken.h, k225-rest-2). */
        char Shown[sizeof E->CommandLine];
        MaskToken(E->CommandLine, Shown, sizeof Shown);
        N = MenuAppend(Out, Size, N, " (");
        N = MenuAppend(Out, Size, N, Shown);
        MenuAppend(Out, Size, N, ")");
    }
}

/* "Choose 1-3, Enter for 1, e to edit one; 1 boots in 3 s". */
static void MenuPromptLine(int Count, int Timeout, char *Out, UINTN Size)
{
    char Last[] = { (char)('0' + Count), 0 };
    char Seconds[4] = { 0 };
    int T = Timeout < 0 ? 0 : Timeout > 99 ? 99 : Timeout, D = 0;
    if (T >= 10) Seconds[D++] = (char)('0' + T / 10);
    Seconds[D++] = (char)('0' + T % 10);
    UINTN N = MenuAppend(Out, Size, 0, "Choose 1-");
    N = MenuAppend(Out, Size, N, Last);
    N = MenuAppend(Out, Size, N, ", Enter for 1, e to edit one; 1 boots in ");
    N = MenuAppend(Out, Size, N, Seconds);
    MenuAppend(Out, Size, N, " s");
}

/* Lists the entries and waits for a choice: its index. Each line is
 * wrapped at its words to the console's width (k133-k106-1); on 80
 * columns every line is as it always was. */
static int MenuChooseOn(MenuEntry *Entries, int Count, int Timeout)
{
    EFI_SIMPLE_TEXT_INPUT_PROTOCOL *In = (EFI_SIMPLE_TEXT_INPUT_PROTOCOL *)ST->ConIn;
    uint32_t Width = MenuColumns();
    char Line[256];
    Print(L"\r\n");
    for (int N = 0; N < Count; N++) {
        MenuEntryLine(&Entries[N], N, Line, sizeof Line);
        LineSayWrapped(Line, Width, 5, MenuSay, 0);
    }
    CHAR16 Last[] = { (CHAR16)(L'0' + Count), 0 };
    MenuPromptLine(Count, Timeout, Line, sizeof Line);
    LineSayWrapped(Line, Width, 0, MenuSay, 0);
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

/* The menu (MenuChooseOn) on a console Columns wide - menu.cfg's
 * `columns`, 0 for none - and the console's and the screen's modes put
 * back after it (k133-k106-2): the kernel's framebuffer is the
 * firmware's, not the menu's. */
static int MenuChoose(MenuEntry *Entries, int Count, int Timeout, int Columns)
{
    MenuScreen Was;
    MenuSetColumns(Columns, &Was);
    int Chosen = MenuChooseOn(Entries, Count, Timeout);
    MenuPutBack(&Was);
    return Chosen;
}

#endif

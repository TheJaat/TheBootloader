/* bootmenu.h - the BIOS loader's boot menu, the parts that do no I/O
 * (TheTaaJ K133, k133-bios-1): menu.cfg read, an entry's path made the
 * boot volume's, the choice made from keys, and the command line put
 * together with A/B's slot. Stage 2's menu.c does the I/O - the keys
 * through the BIOS, the lines on the screen and the serial port - and
 * the host tests (tests/bootmenu_test.c) drive these with keys of their
 * own.
 *
 * The rules are the UEFI loader's (uefi/menu.h), so that one menu.cfg
 * means the same to both loaders:
 *
 *     # comments
 *     timeout 3
 *     entry TheTaaJ | \kernel\kernel.elf |
 *     entry Recovery | \kernel\kernel.elf | recovery
 *
 * A number key boots that entry, Enter the first, and after `timeout`
 * seconds (60 at most) with no key the first boots by itself; any other
 * key stops the countdown. "e", then an entry's number, edits its
 * command line - with the UEFI loader's editor (k133-k106-1:
 * src/boot/uefi/lineedit.h, its keys and its drawing, shared): a
 * cursor that Left/Right/Home/End and Ctrl+A/E move, Backspace and
 * Delete, Ctrl+U/K/W to delete to the start, to the end and the word
 * before the cursor, Escape for the line as it was; Enter boots it.
 * `columns N` asks for a text mode N columns wide (40 or 80 here: the
 * VGA's modes 1 and 3); the menu's lines wrap at their words, and the
 * edited line's field fits, by the console's real width (the BIOS's
 * own count of columns). Lines are at most 255 bytes; names over 47 bytes,
 * paths over 95 and command lines over 127 are cut; at most
 * BOOTMENU_ENTRIES entries. The path "default" is the kernel the loader
 * would boot with no menu - on an installed disk, A/B's choice (K132).
 * The file is ASCII (k133-k106-2): a tab is read as a space, every
 * other byte outside 0x20-0x7E '?', so a path with a non-ASCII name
 * cannot be written in it.
 *
 * Pure C: no library, no globals - stage 2 is freestanding. */

#ifndef TAAJ_BOOTMENU_H
#define TAAJ_BOOTMENU_H

#include <stdint.h>
#include "../../src/boot/uefi/lineedit.h"
#include "masktoken.h"

#define BOOTMENU_ENTRIES 9
/* The BIOS's clock: its tick, 18.2 a second (the PIT's 65536 divider). */
#define BOOTMENU_TICKS_PER_10S 182
/* A key source's answer when the ticks it was given ran out. */
#define BOOTMENU_NO_KEY (-1)
/* For a key source: wait for a key however long it takes. */
#define BOOTMENU_FOREVER 0xFFFFFFFFu
/* The command line given to the kernel: an entry's (127), a space and
 * A/B's "slot=x" (7), the zero. */
#define BOOTMENU_LINE 136
/* A key with no ASCII: this and its scan code (an arrow: 0x100 | 0x4B). */
#define BOOTMENU_SCAN 0x100
/* The PC keyboard's scan codes (set 1, as int 16h gives them) of the
 * keys the editor moves with. */
#define BOOTMENU_SCAN_HOME   0x47
#define BOOTMENU_SCAN_LEFT   0x4B
#define BOOTMENU_SCAN_RIGHT  0x4D
#define BOOTMENU_SCAN_END    0x4F
#define BOOTMENU_SCAN_DELETE 0x53

typedef struct {
    char Name[48];
    char Path[96];
    char CommandLine[128];
} BootMenuEntry;

/* The next key, waited for up to `Ticks` of the BIOS's clock -
 * BOOTMENU_FOREVER: for ever - or BOOTMENU_NO_KEY: its ASCII ('\r' for
 * Enter, 8 for Backspace, 0x1B for Escape, 0x01-0x1A for Ctrl+A..Z), or
 * for a key with none (an arrow, say) BOOTMENU_SCAN and its scan code
 * (BootMenuBiosKey makes this from int 16h's AX). */
typedef int (*BootMenuKey)(void *Context, uint32_t Ticks);
/* A line, or a piece of one, said on the screen and the serial port. */
typedef void (*BootMenuSay)(void *Context, const char *Text);

/* Copies the field [From, To) without the spaces around it, cut to
 * Size - 1 bytes, zero-ended. A tab in it becomes a space, and any
 * other byte that is not printable ASCII (a control byte, DEL, a byte
 * over 0x7E) '?' (k133-k106-2): the names and lines are drawn on the
 * screen and the serial port as they are, where an Escape or a "\r"
 * from the file would move the cursor or start a terminal's sequence. */
static void BootMenuField(const char *From, const char *To, char *Out, uint32_t Size)
{
    while (From < To && (*From == ' ' || *From == '\t')) From++;
    while (To > From && (To[-1] == ' ' || To[-1] == '\t' || To[-1] == '\r')) To--;
    uint32_t N = 0;
    while (From < To && N + 1 < Size) {
        unsigned char C = (unsigned char)*From++;
        Out[N++] = C == '\t' ? ' ' : C < 0x20 || C > 0x7E ? '?' : (char)C;
    }
    Out[N] = 0;
}

static int BootMenuStarts(const char *Text, const char *Word)
{
    while (*Word) {
        if (*Text++ != *Word++) return 0;
    }
    return 1;
}

/* A setting's number: after Word and one space or more (k133-k106-2:
 * "columns  40" too), or 0 if Text is not Word and its value. */
static const char *BootMenuSetting(const char *Text, const char *Word)
{
    while (*Word) {
        if (*Text++ != *Word++) return 0;
    }
    if (*Text != ' ') return 0;
    while (*Text == ' ') Text++;
    return Text;
}

/* Reads menu.cfg's text: its entries (how many), its timeout and the
 * columns it asks for (each left as it was if the file names none;
 * columns 0 to 255, a larger number 0). */
static int BootMenuParse(const char *Text, uint32_t Size, BootMenuEntry *Entries, int *Timeout, int *Columns)
{
    int Count = 0;
    const char *End = Text + Size;
    for (const char *Line = Text; Line < End; ) {
        const char *Stop = Line;
        while (Stop < End && *Stop != '\n') Stop++;
        char Buffer[256];
        BootMenuField(Line, Stop, Buffer, sizeof Buffer);
        Line = Stop + 1;
        if (Buffer[0] == '#' || Buffer[0] == 0) continue;
        const char *Value;
        if ((Value = BootMenuSetting(Buffer, "timeout"))) {
            int Seconds = 0;
            for (const char *P = Value; *P >= '0' && *P <= '9' && Seconds <= 60; P++) Seconds = Seconds * 10 + (*P - '0');
            *Timeout = Seconds > 60 ? 60 : Seconds;
            continue;
        }
        if ((Value = BootMenuSetting(Buffer, "columns"))) {
            int Wanted = 0;
            for (const char *P = Value; *P >= '0' && *P <= '9' && Wanted < 256; P++) Wanted = Wanted * 10 + (*P - '0');
            *Columns = Wanted > 255 ? 0 : Wanted;
            continue;
        }
        if (!BootMenuStarts(Buffer, "entry ") || Count == BOOTMENU_ENTRIES) continue;
        /* NAME | PATH | COMMAND LINE */
        const char *A = Buffer + 6, *Bar1 = A;
        while (*Bar1 && *Bar1 != '|') Bar1++;
        if (!*Bar1) continue;
        const char *Bar2 = Bar1 + 1;
        while (*Bar2 && *Bar2 != '|') Bar2++;
        const char *LineEnd = Bar2;
        while (*LineEnd) LineEnd++;
        BootMenuEntry *E = &Entries[Count];
        BootMenuField(A, Bar1, E->Name, sizeof E->Name);
        BootMenuField(Bar1 + 1, Bar2, E->Path, sizeof E->Path);
        BootMenuField(*Bar2 ? Bar2 + 1 : Bar2, LineEnd, E->CommandLine, sizeof E->CommandLine);
        if (E->Path[0] == 0) continue;
        Count++;
    }
    return Count;
}

/* 1 if the entry's path is "default": the loader's own choice. */
static int BootMenuIsDefault(const char *Path)
{
    const char *Word = "default";
    while (*Word && *Path == *Word) {
        Path++;
        Word++;
    }
    return *Word == 0 && *Path == 0;
}

/* An entry's path, as menu.cfg writes it for the UEFI loader
 * ("\kernel\kernel.elf"), as stage 2's file systems open it: no leading
 * separator, '/' between names, and upper case for ISO 9660 (`Upper`),
 * whose names on a TheTaaJ CD are upper case and compared exactly; FAT
 * compares without case. 0 if it does not fit in `Size`. */
static int BootMenuVolumePath(const char *Path, int Upper, char *Out, uint32_t Size)
{
    while (*Path == '\\' || *Path == '/') Path++;
    uint32_t N = 0;
    for (; *Path; Path++) {
        if (N + 1 >= Size) return 0;
        char C = *Path == '\\' ? '/' : *Path;
        if (Upper && C >= 'a' && C <= 'z') C = (char)(C - 'a' + 'A');
        Out[N++] = C;
    }
    Out[N] = 0;
    return N > 0;
}

/* The kernel's command line: `Line` (an entry's, or "") and, if `Slot`
 * is not 0, "slot=" and it last - as the UEFI loader puts them (the
 * kernel hands "slot=" to init, which marks that kernel good). Cut to
 * fit `Size`, the slot kept whole. */
static void BootMenuCommandLine(const char *Line, char Slot, char *Out, uint32_t Size)
{
    uint32_t Room = Slot ? Size - 8 : Size - 1;
    uint32_t N = 0;
    while (Line[N] && N < Room) {
        Out[N] = Line[N];
        N++;
    }
    if (Slot) {
        if (N > 0) Out[N++] = ' ';
        const char *Word = "slot=";
        while (*Word) Out[N++] = *Word++;
        Out[N++] = Slot;
    }
    Out[N] = 0;
}

/* int 16h's AX (AL the ASCII, AH the scan code) as a BootMenuKey: the
 * ASCII, or for a key with none - AL 0, or 0xE0 for an enhanced
 * keyboard's grey keys - BOOTMENU_SCAN and the scan code. */
static int BootMenuBiosKey(uint32_t Ax)
{
    uint32_t Ascii = Ax & 0xFF, Scan = (Ax >> 8) & 0xFF;
    if (Ascii == 0 || Ascii == 0xE0) return BOOTMENU_SCAN | (int)Scan;
    return (int)Ascii;
}

/* A BootMenuKey as lineedit.h's LineKey takes it. */
static int BootMenuLineKey(int Key)
{
    if (Key < BOOTMENU_SCAN) return Key;
    switch (Key & 0xFF) {
    case BOOTMENU_SCAN_LEFT:   return LINE_KEY_LEFT;
    case BOOTMENU_SCAN_RIGHT:  return LINE_KEY_RIGHT;
    case BOOTMENU_SCAN_HOME:   return LINE_KEY_HOME;
    case BOOTMENU_SCAN_END:    return LINE_KEY_END;
    case BOOTMENU_SCAN_DELETE: return LINE_KEY_DELETE;
    }
    return 0;
}

/* Edits an entry's command line on a console Columns wide: lineedit.h
 * does what each key does and draws the line (as the UEFI loader's
 * MenuEdit), the help wrapped to the width first; Enter ends. */
static void BootMenuEdit(BootMenuEntry *E, uint32_t Columns, BootMenuKey Key, BootMenuSay Say, void *Context)
{
    LineEdit L;
    char Saved[sizeof E->CommandLine];
    uint32_t Field = LineFieldWidth(Columns);
    LineBegin(&L, E->CommandLine, sizeof E->CommandLine);
    LineSave(&L, Saved);
    LineSayWrapped(LINE_EDIT_HELP, Columns, 2, Say, Context);
    LineDraw(&L, Field, Say, Context);
    for (;;) {
        int C = Key(Context, BOOTMENU_FOREVER);
        if (C == BOOTMENU_NO_KEY) continue;
        int Changed = LineKey(&L, BootMenuLineKey(C));
        if (Changed == LINE_DONE) break;
        if (Changed) LineDraw(&L, Field, Say, Context);
    }
    Say(Context, "\n");
}

/* Appends Text to Out (Size bytes, N used), cut to fit, zero-ended. */
static uint32_t BootMenuAppend(char *Out, uint32_t Size, uint32_t N, const char *Text)
{
    while (*Text && N + 1 < Size) Out[N++] = *Text++;
    Out[N] = 0;
    return N;
}

/* Lists the entries and waits for a choice: its index. Columns: the
 * console's width - each line wrapped at its words to it (on 80, every
 * line as it always was) and the editor's field fitted to it. */
static int BootMenuChoose(BootMenuEntry *Entries, int Count, int Timeout, uint32_t Columns, BootMenuKey Key, BootMenuSay Say, void *Context)
{
    char Line[256];
    Say(Context, "\n");
    for (int N = 0; N < Count; N++) {
        char Number[] = { ' ', ' ', (char)('1' + N), '.', ' ', 0 };
        uint32_t At = BootMenuAppend(Line, sizeof Line, 0, Number);
        At = BootMenuAppend(Line, sizeof Line, At, Entries[N].Name);
        if (Entries[N].CommandLine[0]) {
            /* A token's value hidden (masktoken.h, k225-rest-2). */
            char Shown[sizeof Entries[N].CommandLine];
            MaskToken(Entries[N].CommandLine, Shown, sizeof Shown);
            At = BootMenuAppend(Line, sizeof Line, At, " (");
            At = BootMenuAppend(Line, sizeof Line, At, Shown);
            BootMenuAppend(Line, sizeof Line, At, ")");
        }
        LineSayWrapped(Line, Columns, 5, Say, Context);
    }
    char Last[] = { (char)('0' + Count), 0 };
    char Seconds[4] = { 0 };
    int T = Timeout < 0 ? 0 : Timeout > 99 ? 99 : Timeout, D = 0;
    if (T >= 10) Seconds[D++] = (char)('0' + T / 10);
    Seconds[D++] = (char)('0' + T % 10);
    uint32_t At = BootMenuAppend(Line, sizeof Line, 0, "Choose 1-");
    At = BootMenuAppend(Line, sizeof Line, At, Last);
    At = BootMenuAppend(Line, sizeof Line, At, ", Enter for 1, e to edit one; 1 boots in ");
    At = BootMenuAppend(Line, sizeof Line, At, Seconds);
    BootMenuAppend(Line, sizeof Line, At, " s");
    LineSayWrapped(Line, Columns, 0, Say, Context);
    /* The countdown in the BIOS's ticks, as one wait; a key that is not
     * a choice stops it, and the waits are for ever from then on. */
    uint32_t Left = (uint32_t)Timeout * BOOTMENU_TICKS_PER_10S / 10;
    int Counting = 1;
    for (;;) {
        int C = Key(Context, Counting ? Left : BOOTMENU_FOREVER);
        if (C == BOOTMENU_NO_KEY) {
            if (Counting) return 0;
            continue;
        }
        if (C >= '1' && C < '1' + Count) return C - '1';
        if (C == '\r' || C == '\n') return 0;
        if (C == 'e') {
            Say(Context, "Edit which? 1-");
            Say(Context, Last);
            Say(Context, "\n");
            for (;;) {
                int Which = Key(Context, BOOTMENU_FOREVER);
                if (Which >= '1' && Which < '1' + Count) {
                    BootMenuEdit(&Entries[Which - '1'], Columns, Key, Say, Context);
                    return Which - '1';
                }
            }
        }
        Counting = 0;
    }
}

#endif

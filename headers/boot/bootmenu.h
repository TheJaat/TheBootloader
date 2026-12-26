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
 * command line: keys typed are added, Backspace takes the last off,
 * Enter boots it. Lines are at most 255 bytes; names over 47 bytes,
 * paths over 95 and command lines over 127 are cut; at most
 * BOOTMENU_ENTRIES entries. The path "default" is the kernel the loader
 * would boot with no menu - on an installed disk, A/B's choice (K132).
 *
 * Pure C: no library, no globals - stage 2 is freestanding. */

#ifndef TAAJ_BOOTMENU_H
#define TAAJ_BOOTMENU_H

#include <stdint.h>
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

typedef struct {
    char Name[48];
    char Path[96];
    char CommandLine[128];
} BootMenuEntry;

/* The next key (its ASCII: '\r' for Enter, 8 for Backspace; 0 for a key
 * with none, an arrow say), waited for up to `Ticks` of the BIOS's
 * clock - BOOTMENU_FOREVER: for ever - or BOOTMENU_NO_KEY. */
typedef int (*BootMenuKey)(void *Context, uint32_t Ticks);
/* A line, or a piece of one, said on the screen and the serial port. */
typedef void (*BootMenuSay)(void *Context, const char *Text);

/* Copies the field [From, To) without the spaces around it, cut to
 * Size - 1 bytes, zero-ended. */
static void BootMenuField(const char *From, const char *To, char *Out, uint32_t Size)
{
    while (From < To && (*From == ' ' || *From == '\t')) From++;
    while (To > From && (To[-1] == ' ' || To[-1] == '\t' || To[-1] == '\r')) To--;
    uint32_t N = 0;
    while (From < To && N + 1 < Size) Out[N++] = *From++;
    Out[N] = 0;
}

static int BootMenuStarts(const char *Text, const char *Word)
{
    while (*Word) {
        if (*Text++ != *Word++) return 0;
    }
    return 1;
}

/* Reads menu.cfg's text: its entries (how many) and its timeout (left
 * as it was if the file names none). */
static int BootMenuParse(const char *Text, uint32_t Size, BootMenuEntry *Entries, int *Timeout)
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
        if (BootMenuStarts(Buffer, "timeout ")) {
            int Seconds = 0;
            for (const char *P = Buffer + 8; *P >= '0' && *P <= '9' && Seconds <= 60; P++) Seconds = Seconds * 10 + (*P - '0');
            *Timeout = Seconds > 60 ? 60 : Seconds;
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

static void BootMenuSayNumber(BootMenuSay Say, void *Context, int Value)
{
    char Text[12];
    int N = sizeof Text - 1;
    Text[N] = 0;
    do {
        Text[--N] = (char)('0' + Value % 10);
        Value /= 10;
    } while (Value > 0 && N > 0);
    Say(Context, Text + N);
}

/* Edits an entry's command line: keys typed are added to it, Backspace
 * takes the last off, Enter ends. */
static void BootMenuEdit(BootMenuEntry *E, BootMenuKey Key, BootMenuSay Say, void *Context)
{
    uint32_t N = 0;
    while (E->CommandLine[N]) N++;
    Say(Context, "  command line: ");
    Say(Context, E->CommandLine);
    for (;;) {
        int C = Key(Context, BOOTMENU_FOREVER);
        if (C == '\r' || C == '\n') break;
        if (C == 8) {
            if (N > 0) {
                E->CommandLine[--N] = 0;
                Say(Context, "\b \b");
            }
        } else if (C >= 0x20 && C < 0x7F && N + 1 < sizeof E->CommandLine) {
            E->CommandLine[N++] = (char)C;
            E->CommandLine[N] = 0;
            char Echo[2] = { (char)C, 0 };
            Say(Context, Echo);
        }
    }
    Say(Context, "\n");
}

/* Lists the entries and waits for a choice: its index. */
static int BootMenuChoose(BootMenuEntry *Entries, int Count, int Timeout, BootMenuKey Key, BootMenuSay Say, void *Context)
{
    Say(Context, "\n");
    for (int N = 0; N < Count; N++) {
        char Number[] = { ' ', ' ', (char)('1' + N), '.', ' ', 0 };
        Say(Context, Number);
        Say(Context, Entries[N].Name);
        if (Entries[N].CommandLine[0]) {
            /* A token's value hidden (masktoken.h). */
            char Shown[sizeof Entries[N].CommandLine];
            MaskToken(Entries[N].CommandLine, Shown, sizeof Shown);
            Say(Context, " (");
            Say(Context, Shown);
            Say(Context, ")");
        }
        Say(Context, "\n");
    }
    char Last[] = { (char)('0' + Count), 0 };
    Say(Context, "Choose 1-");
    Say(Context, Last);
    Say(Context, ", Enter for 1, e to edit one; 1 boots in ");
    BootMenuSayNumber(Say, Context, Timeout);
    Say(Context, " s\n");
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
                    BootMenuEdit(&Entries[Which - '1'], Key, Say, Context);
                    return Which - '1';
                }
            }
        }
        Counting = 0;
    }
}

#endif

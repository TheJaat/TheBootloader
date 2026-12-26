/* lineedit.h - the boot menu's line editor (TheTaaJ K133, menu-edit-1).
 *
 * The command line an entry is edited in (menu.h's MenuEdit), with a
 * cursor: characters go in where the cursor is, Backspace takes the one
 * before it, Delete the one under it, Left/Right/Home/End move it. A
 * line wider than its field on the screen is shown through a window
 * that follows the cursor. Since menu-edit-2: the readline keys too -
 * delete to the start, to the end, the word before the cursor - and
 * the line given back as it was when editing began (Escape).
 *
 * Pure C - no firmware, no screen: the buffer, its length, the cursor
 * and the window, and what each key does to them. So the host tests
 * (tests/lineedit_test.c, built by stage 2's 32-bit compiler) run the
 * very code the loader runs, as with crashrec.h and relocate.h. MenuEdit
 * only reads keys and draws what LineWindow says is visible. */

#ifndef TAAJ_LINEEDIT_H
#define TAAJ_LINEEDIT_H

#include <stdint.h>

typedef struct {
    char    *Text;      /* zero-ended, always */
    uint32_t Length;    /* bytes before the zero */
    uint32_t Capacity;  /* the buffer's size, the zero included */
    uint32_t Cursor;    /* 0..Length: before which byte the next goes */
    uint32_t Start;     /* the first byte shown in the field */
    char    *Saved;     /* the line as editing began (LineSave), or 0 */
} LineEdit;

/* Begins editing Text (zero-ended, in a buffer of Capacity bytes) with
 * the cursor at its end, as the old editor appended there. A Text
 * longer than the buffer allows is cut to Capacity - 1. */
static void LineBegin(LineEdit *L, char *Text, uint32_t Capacity)
{
    L->Text = Text;
    L->Capacity = Capacity;
    L->Length = 0;
    while (L->Length + 1 < Capacity && Text[L->Length]) L->Length++;
    if (Capacity) Text[L->Length] = 0;
    L->Cursor = L->Length;
    L->Start = 0;
    L->Saved = 0;
}

/* Keeps a copy of the line as it is now in Copy - a buffer of the same
 * Capacity - for LineRevert (menu-edit-2). A separate call, not part of
 * LineBegin, so the editor itself owns no memory: the caller gives the
 * copy's buffer (MenuEdit's stack). */
static void LineSave(LineEdit *L, char *Copy)
{
    for (uint32_t I = 0; I <= L->Length && I < L->Capacity; I++) Copy[I] = L->Text[I];
    L->Saved = Copy;
}

/* Escape: the line given back as LineSave kept it, the cursor at its
 * end and the window back at the start, as when editing began. 0 if
 * nothing was kept or the line is already that (nothing to redraw). */
static int LineRevert(LineEdit *L)
{
    if (!L->Saved || L->Capacity == 0) return 0;
    uint32_t N = 0;
    while (N < L->Length && L->Saved[N] == L->Text[N]) N++;
    if (N == L->Length && L->Saved[N] == 0) {
        /* The same text; only the cursor may have moved, and the old
         * editor's "as it began" is the cursor at the end. */
        int Moved = L->Cursor != L->Length;
        L->Cursor = L->Length;
        return Moved;
    }
    L->Length = 0;
    while (L->Length + 1 < L->Capacity && L->Saved[L->Length]) {
        L->Text[L->Length] = L->Saved[L->Length];
        L->Length++;
    }
    L->Text[L->Length] = 0;
    L->Cursor = L->Length;
    L->Start = 0;
    return 1;
}

/* Puts the printable character C before the cursor. 0 if refused: not
 * printable ASCII, or the buffer full (the zero needs its byte). */
static int LineInsert(LineEdit *L, char C)
{
    if (C < 0x20 || C > 0x7E || L->Length + 1 >= L->Capacity) return 0;
    for (uint32_t I = L->Length + 1; I > L->Cursor; I--) L->Text[I] = L->Text[I - 1];
    L->Text[L->Cursor++] = C;
    L->Length++;
    return 1;
}

/* Takes away Count bytes from At (At + Count <= Length), the rest -
 * the zero included - moved down. */
static void LineRemoveRange(LineEdit *L, uint32_t At, uint32_t Count)
{
    for (uint32_t I = At; I + Count <= L->Length; I++) L->Text[I] = L->Text[I + Count];
    L->Length -= Count;
}

/* Takes away the byte at At (< Length), the rest moved down. */
static void LineRemove(LineEdit *L, uint32_t At)
{
    LineRemoveRange(L, At, 1);
}

/* Backspace: the byte before the cursor. 0 if there is none. */
static int LineBackspace(LineEdit *L)
{
    if (L->Cursor == 0) return 0;
    LineRemove(L, --L->Cursor);
    return 1;
}

/* Delete: the byte under the cursor. 0 at the end of the line. */
static int LineDelete(LineEdit *L)
{
    if (L->Cursor >= L->Length) return 0;
    LineRemove(L, L->Cursor);
    return 1;
}

/* Ctrl+U (menu-edit-2): everything before the cursor, as readline
 * and a Unix terminal do. 0 if the cursor is at the start. */
static int LineKillStart(LineEdit *L)
{
    if (L->Cursor == 0) return 0;
    LineRemoveRange(L, 0, L->Cursor);
    L->Cursor = 0;
    return 1;
}

/* Ctrl+K: the cursor's byte and everything after it. 0 at the end. */
static int LineKillEnd(LineEdit *L)
{
    if (L->Cursor >= L->Length) return 0;
    L->Length = L->Cursor;
    L->Text[L->Length] = 0;
    return 1;
}

/* Ctrl+W: the word before the cursor - the spaces just before it, then
 * the non-spaces before those (readline's unix-word-rubout: words end
 * at spaces only, so "aslr=off" goes as one). A command line's words
 * are its space-separated options, the thing one takes out. 0 if the
 * cursor is at the start. */
static int LineKillWord(LineEdit *L)
{
    uint32_t From = L->Cursor;
    while (From > 0 && L->Text[From - 1] == ' ') From--;
    while (From > 0 && L->Text[From - 1] != ' ') From--;
    if (From == L->Cursor) return 0;
    LineRemoveRange(L, From, L->Cursor - From);
    L->Cursor = From;
    return 1;
}

static void LineLeft(LineEdit *L)  { if (L->Cursor > 0) L->Cursor--; }
static void LineRight(LineEdit *L) { if (L->Cursor < L->Length) L->Cursor++; }
static void LineHome(LineEdit *L)  { L->Cursor = 0; }
static void LineEnd(LineEdit *L)   { L->Cursor = L->Length; }

/* Moves the window so a field Width cells wide shows the cursor: the
 * cursor may stand after the last byte, so it needs a cell of its own
 * there - at most Width - 1 bytes before it are shown. When the line
 * got shorter, the window comes back so the field stays filled. Width
 * 0 or 1 shows only the cursor. */
static void LineWindow(LineEdit *L, uint32_t Width)
{
    if (Width < 2) {
        L->Start = L->Cursor;
        return;
    }
    if (L->Cursor < L->Start) L->Start = L->Cursor;
    if (L->Cursor - L->Start > Width - 1) L->Start = L->Cursor - (Width - 1);
    /* As far back as the line's end allows (Length + 1 cells with the
     * cursor's), never past the cursor's own rule above. */
    uint32_t Fill = L->Length + 1 > Width ? L->Length + 1 - Width : 0;
    if (L->Start > Fill) L->Start = Fill;
}

/* How many bytes the field shows from Start, at most Width. */
static uint32_t LineShown(const LineEdit *L, uint32_t Width)
{
    uint32_t Left = L->Length - L->Start;
    return Left < Width ? Left : Width;
}

/* ---- keys, shared by both loaders (k133-k106-1) ----------------------
 *
 * The UEFI loader's MenuEdit and the BIOS loader's BootMenuEdit
 * (headers/boot/bootmenu.h) read their keys each in their firmware's
 * way, then hand them here as one of: a character (printable ASCII, 8
 * for Backspace, '\r' or '\n' for Enter, 0x1B for Escape, 0x01-0x1A
 * for Ctrl+A..Z) or one of the LINE_KEY_* below for the keys that have
 * no character - EFI's scan codes and the BIOS's are not the same, so
 * each loader names them. So both editors have the same keys, and the
 * host tests drive the code both run. */
#define LINE_KEY_LEFT   0x101
#define LINE_KEY_RIGHT  0x102
#define LINE_KEY_HOME   0x103
#define LINE_KEY_END    0x104
#define LINE_KEY_DELETE 0x105
#define LINE_KEY_ESC    0x106

#define LINE_CTRL_A 0x01
#define LINE_CTRL_E 0x05
#define LINE_CTRL_K 0x0B
#define LINE_CTRL_U 0x15
#define LINE_CTRL_W 0x17
#define LINE_CHAR_ESC 0x1B

/* LineKey's answer for Enter: editing is done. */
#define LINE_DONE (-1)

/* What Key does to the line: LINE_DONE for Enter, 1 if the line or the
 * cursor changed (the caller redraws), 0 if nothing did. */
static int LineKey(LineEdit *L, int Key)
{
    switch (Key) {
    case '\r':
    case '\n':
        return LINE_DONE;
    case 8:              return LineBackspace(L);
    case LINE_KEY_DELETE: return LineDelete(L);
    case LINE_KEY_ESC:
    case LINE_CHAR_ESC:  return LineRevert(L);
    case LINE_CTRL_U:    return LineKillStart(L);
    case LINE_CTRL_K:    return LineKillEnd(L);
    case LINE_CTRL_W:    return LineKillWord(L);
    case LINE_KEY_LEFT:  LineLeft(L); return 1;
    case LINE_KEY_RIGHT: LineRight(L); return 1;
    case LINE_KEY_HOME:
    case LINE_CTRL_A:    LineHome(L); return 1;
    case LINE_KEY_END:
    case LINE_CTRL_E:    LineEnd(L); return 1;
    }
    if (Key >= 0x20 && Key < 0x7F) return LineInsert(L, (char)Key);
    return 0;
}

/* The keys, said above the line when editing begins: 79 cells, so one
 * row of an 80-column console; a narrower one gets it wrapped
 * (LineFit). */
#define LINE_EDIT_HELP "  Enter boots, Esc undoes all, Ctrl+A/E home/end, Ctrl+U/K/W del start/end/word"

/* The prompt before the edited line, and its cells. */
#define LINE_PROMPT      "  command line: "
#define LINE_PROMPT_SIZE 16

/* The edited line's field on a console Columns wide: after the prompt,
 * to the next-to-last column - the last is left alone, as writing there
 * wraps the cursor to the next row on some consoles (and the cursor's
 * steps back are on one row). At least 2 (LineWindow's cursor and one
 * byte), however narrow the console. */
static uint32_t LineFieldWidth(uint32_t Columns)
{
    return Columns > LINE_PROMPT_SIZE + 3 ? Columns - LINE_PROMPT_SIZE - 1 : 2;
}

/* How many bytes of Text (no '\n' in it) go on a row of a console
 * Width cells wide, so that a menu's lines wrap at their words on a
 * console not 80 wide: all of it if it fits in Width - 1 cells (the
 * last column left alone, as for the field); else up to its last space
 * that fits, and a word longer than the row is cut. *Next is where the
 * next row starts: the spaces at the break skipped. Width under 2 is
 * taken as 2. */
static uint32_t LineFit(const char *Text, uint32_t Width, uint32_t *Next)
{
    uint32_t Room = Width < 2 ? 1 : Width - 1;
    uint32_t Length = 0;
    while (Text[Length]) Length++;
    uint32_t Take = Length;
    if (Length > Room) {
        /* A break after the leading spaces only: "  1. Name" is not
         * broken before its number. */
        uint32_t Lead = 0;
        while (Text[Lead] == ' ') Lead++;
        Take = Room;
        while (Take > Lead && Text[Take] != ' ') Take--;
        if (Take <= Lead) Take = Room;
    }
    uint32_t After = Take;
    while (Text[After] == ' ') After++;
    /* The spaces before the break are not shown either. */
    while (Take > 0 && Text[Take - 1] == ' ') Take--;
    if (Next) *Next = After;
    return Take;
}

/* A line said wrapped at its words to Width (LineFit), each row after
 * the first indented by Indent spaces (at most 16), each row ended with
 * "\n": Say is given pieces of at most 64 bytes, zero-ended. */
static void LineSayWrapped(const char *Text, uint32_t Width, uint32_t Indent,
                           void (*Say)(void *Context, const char *Text), void *Context)
{
    char Piece[65];
    if (Indent > 16) Indent = 16;
    if (Width < Indent + 4) Indent = 0;
    int First = 1;
    do {
        uint32_t Next, Pad = First ? 0 : Indent;
        uint32_t Take = LineFit(Text, Width - Pad, &Next);
        uint32_t N = 0;
        for (; N < Pad; N++) Piece[N] = ' ';
        for (uint32_t I = 0; I < Take; I++) {
            if (N == 64) {
                Piece[N] = 0;
                Say(Context, Piece);
                N = 0;
            }
            Piece[N++] = Text[I];
        }
        Piece[N] = 0;
        Say(Context, Piece);
        Say(Context, "\n");
        Text += Next;
        First = 0;
    } while (*Text);
}

/* Draws the line through its window as the loaders' consoles take it:
 * "\r", the prompt, the field (the line's visible bytes, then spaces to
 * its width), then the cursor put back with backspaces - which both
 * consoles take as "one column left", erasing nothing - so no cursor
 * positioning is needed and a serial console sees plain \r and \b.
 * Field is LineFieldWidth's. Say as for LineSayWrapped. */
static void LineDraw(LineEdit *L, uint32_t Field,
                     void (*Say)(void *Context, const char *Text), void *Context)
{
    char Piece[65];
    LineWindow(L, Field);
    Say(Context, "\r" LINE_PROMPT);
    uint32_t Shown = LineShown(L, Field), N = 0;
    for (uint32_t I = 0; I < Field; I++) {
        if (N == 64) {
            Piece[N] = 0;
            Say(Context, Piece);
            N = 0;
        }
        Piece[N++] = I < Shown ? L->Text[L->Start + I] : ' ';
    }
    uint32_t Steps = Field - (L->Cursor - L->Start);
    for (uint32_t I = 0; I < Steps; I++) {
        if (N == 64) {
            Piece[N] = 0;
            Say(Context, Piece);
            N = 0;
        }
        Piece[N++] = '\b';
    }
    Piece[N] = 0;
    Say(Context, Piece);
}

#endif

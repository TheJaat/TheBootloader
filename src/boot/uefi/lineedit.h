/* lineedit.h - the boot menu's line editor (TheTaaJ K133, menu-edit-1).
 *
 * The command line an entry is edited in (menu.h's MenuEdit), with a
 * cursor: characters go in where the cursor is, Backspace takes the one
 * before it, Delete the one under it, Left/Right/Home/End move it. A
 * line wider than its field on the screen is shown through a window
 * that follows the cursor.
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

/* Takes away the byte at At (< Length), the rest moved down. */
static void LineRemove(LineEdit *L, uint32_t At)
{
    for (uint32_t I = At; I < L->Length; I++) L->Text[I] = L->Text[I + 1];
    L->Length--;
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

#endif

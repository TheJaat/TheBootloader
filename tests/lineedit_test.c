/* lineedit_test.c - the boot menu's line editor (TheTaaJ K133,
 * menu-edit-1): the UEFI loader's lineedit.h, pure C, run here with
 * stage 2's compiler as crashrec.h and relocate.h are. */

#include "harness.h"
#include "../src/boot/uefi/lineedit.h"

static int same(const LineEdit *L, const char *Want)
{
    uint32_t N = 0;
    while (Want[N] && N < L->Length && L->Text[N] == Want[N]) N++;
    return Want[N] == 0 && N == L->Length && L->Text[N] == 0;
}

static void typed(LineEdit *L, const char *Keys)
{
    while (*Keys) LineInsert(L, *Keys++);
}

/* What was said, joined (LineSayWrapped's and LineDraw's pieces). */
static char Said[1024];
static uint32_t SaidLength;
static void say(void *Context, const char *Text)
{
    (void)Context;
    while (*Text && SaidLength + 1 < sizeof Said) Said[SaidLength++] = *Text++;
    Said[SaidLength] = 0;
}

static int said_is(const char *Want)
{
    uint32_t N = 0;
    while (Want[N] && Want[N] == Said[N]) N++;
    return Want[N] == 0 && Said[N] == 0;
}

/* k133-k106-1: LineKey, the keys both loaders hand over. */
static void keys_tests(void)
{
    char Line[24];
    char Saved[sizeof Line];
    LineEdit L;
    set_bytes(Line, 0x55, sizeof Line);
    copy_bytes(Line, "recovery", 9);
    LineBegin(&L, Line, sizeof Line);
    LineSave(&L, Saved);
    CHECK(LineKey(&L, '\r') == LINE_DONE && LineKey(&L, '\n') == LINE_DONE, "Enter not done");
    CHECK(same(&L, "recovery"), "Enter changed the line");
    CHECK(LineKey(&L, 'x') == 1 && same(&L, "recoveryx"), "a printable key not put in");
    CHECK(LineKey(&L, 8) == 1 && same(&L, "recovery"), "Backspace");
    CHECK(LineKey(&L, LINE_KEY_LEFT) == 1 && L.Cursor == 7, "Left");
    CHECK(LineKey(&L, LINE_KEY_RIGHT) == 1 && L.Cursor == 8, "Right");
    CHECK(LineKey(&L, LINE_KEY_HOME) == 1 && L.Cursor == 0, "Home");
    CHECK(LineKey(&L, LINE_KEY_END) == 1 && L.Cursor == 8, "End");
    CHECK(LineKey(&L, LINE_CTRL_A) == 1 && L.Cursor == 0, "Ctrl+A");
    CHECK(LineKey(&L, LINE_KEY_DELETE) == 1 && same(&L, "ecovery"), "Delete");
    CHECK(LineKey(&L, LINE_CTRL_E) == 1 && L.Cursor == 7, "Ctrl+E");
    CHECK(LineKey(&L, LINE_KEY_DELETE) == 0, "Delete at the end said changed");
    CHECK(LineKey(&L, LINE_KEY_ESC) == 1 && same(&L, "recovery"), "Escape (a scan code)");
    LineKey(&L, 'y');
    CHECK(LineKey(&L, LINE_CHAR_ESC) == 1 && same(&L, "recovery"), "Escape (a character)");
    L.Cursor = 4;
    CHECK(LineKey(&L, LINE_CTRL_K) == 1 && same(&L, "reco"), "Ctrl+K");
    L.Cursor = 2;
    CHECK(LineKey(&L, LINE_CTRL_U) == 1 && same(&L, "co") && L.Cursor == 0, "Ctrl+U");
    LineKey(&L, LINE_CTRL_E);
    LineKey(&L, ' ');
    CHECK(LineKey(&L, LINE_CTRL_W) == 1 && same(&L, ""), "Ctrl+W");
    /* Keys the editor has no use for: nothing, not even a redraw. */
    CHECK(LineKey(&L, 0) == 0 && LineKey(&L, '\t') == 0 && LineKey(&L, 0x7F) == 0 && LineKey(&L, 0x80) == 0
          && LineKey(&L, 0x1C) == 0 && LineKey(&L, 0x107) == 0 && same(&L, ""), "a key of no use did something");
}

/* k133-k106-1: the field, the wrapping, the drawing - by the width. */
static void layout_tests(void)
{
    CHECK(LineFieldWidth(80) == 63, "the field on 80 columns not mode 0's 63");
    CHECK(LineFieldWidth(40) == 23 && LineFieldWidth(132) == 115, "the field not to the next-to-last column");
    CHECK(LineFieldWidth(16) == 2 && LineFieldWidth(0) == 2 && LineFieldWidth(20) == 3, "a field under 2 cells on a narrow console");

    uint32_t Next;
    CHECK(LineFit("short", 80, &Next) == 5 && Next == 5, "a line that fits not whole");
    /* 10 columns: 9 cells; "aaaa bbbb cccc" breaks after "aaaa bbbb". */
    CHECK(LineFit("aaaa bbbb cccc", 10, &Next) == 9 && Next == 10, "not broken at the last space that fits");
    CHECK(LineFit("aaaa  bbbbbbb", 10, &Next) == 4 && Next == 6, "the spaces at a break shown or not skipped");
    CHECK(LineFit("abcdefghijkl", 10, &Next) == 9 && Next == 9, "a word longer than the row not cut at it");
    CHECK(LineFit("  abcdefghijkl", 10, &Next) == 9 && Next == 9, "broken inside the leading spaces");
    CHECK(LineFit("abcdefghi", 10, &Next) == 9, "nine bytes on ten columns not one row");
    CHECK(LineFit("abcdefghij", 10, &Next) == 9, "ten bytes on ten columns took the last column");
    CHECK(LineFit("ab cd", 0, &Next) == 1 && Next == 1, "width 0 not taken as 2");

    SaidLength = 0;
    LineSayWrapped("aaaa bbbb cccc dddd", 10, 2, say, 0);
    CHECK(said_is("aaaa bbbb\n  cccc\n  dddd\n"), "not wrapped with the rows after the first indented");
    SaidLength = 0;
    LineSayWrapped("one", 80, 5, say, 0);
    CHECK(said_is("one\n"), "a line that fits changed");
    SaidLength = 0;
    LineSayWrapped("aaaa bbbb", 4, 5, say, 0);
    CHECK(said_is("aaa\na\nbbb\nb\n"), "an indent wider than a tiny row kept");
    /* Longer than one piece of 64: still whole. */
    char Long[200];
    for (int I = 0; I < 150; I++) Long[I] = 'a' + I % 26;
    Long[150] = 0;
    SaidLength = 0;
    LineSayWrapped(Long, 200, 0, say, 0);
    CHECK(SaidLength == 151 && Said[150] == '\n' && Said[64] == Long[64] && Said[149] == Long[149], "a line over 64 bytes not said whole");

    /* LineDraw: "\r", the prompt, the field, the steps back. */
    char Line[24];
    LineEdit L;
    copy_bytes(Line, "abcdef", 7);
    LineBegin(&L, Line, sizeof Line);
    SaidLength = 0;
    LineDraw(&L, 4, say, 0);
    CHECK(said_is("\r  command line: def \b"), "the end of a line wider than the field not drawn, the cursor not after it");
    LineHome(&L);
    SaidLength = 0;
    LineDraw(&L, 4, say, 0);
    CHECK(said_is("\r  command line: abcd\b\b\b\b"), "the cursor not drawn at the start");
    L.Cursor = 2;
    SaidLength = 0;
    LineDraw(&L, 8, say, 0);
    CHECK(said_is("\r  command line: abcdef  \b\b\b\b\b\b"), "the field not filled with spaces, or the cursor not at 2");
    /* A field over 64 cells: whole, in pieces. */
    SaidLength = 0;
    LineDraw(&L, 115, say, 0);
    CHECK(SaidLength == 16 + 1 + 115 + 113, "a field of 115 cells not drawn whole");
}

void lineedit_tests(void)
{
    /* Every buffer filled with 0x55 first: a byte the editor forgets to
     * write (the zero that ends the line, above all) shows. */
    char Buffer[16];
    set_bytes(Buffer, 0x55, sizeof Buffer);

    /* Begun with the cursor at the end, as the old editor appended. */
    copy_bytes(Buffer, "quiet", 6);
    LineEdit L;
    LineBegin(&L, Buffer, sizeof Buffer);
    CHECK(L.Length == 5 && L.Cursor == 5 && L.Start == 0, "begun with the cursor not at the end");
    typed(&L, " x");
    CHECK(same(&L, "quiet x"), "typed at the end");

    /* In the middle and at the start: the rest moves up, the zero too. */
    LineHome(&L);
    CHECK(L.Cursor == 0, "Home");
    typed(&L, "A");
    CHECK(same(&L, "Aquiet x") && L.Cursor == 1, "typed at the start");
    LineRight(&L); LineRight(&L);
    typed(&L, "-");
    CHECK(same(&L, "Aqu-iet x") && L.Cursor == 4, "typed in the middle");

    /* Backspace takes the one before the cursor, Delete the one under. */
    CHECK(LineBackspace(&L) && same(&L, "Aquiet x") && L.Cursor == 3, "Backspace in the middle");
    CHECK(LineDelete(&L) && same(&L, "Aquet x") && L.Cursor == 3, "Delete in the middle");
    LineHome(&L);
    CHECK(!LineBackspace(&L) && same(&L, "Aquet x"), "Backspace at the start took something");
    CHECK(LineDelete(&L) && same(&L, "quet x") && L.Cursor == 0, "Delete at the start");
    LineEnd(&L);
    CHECK(L.Cursor == L.Length, "End");
    CHECK(!LineDelete(&L) && same(&L, "quet x"), "Delete at the end took something");
    CHECK(LineBackspace(&L) && same(&L, "quet ") && L.Cursor == 5, "Backspace at the end");

    /* Left and Right stop at the ends. */
    LineEnd(&L); LineRight(&L);
    CHECK(L.Cursor == L.Length, "Right past the end");
    LineHome(&L); LineLeft(&L);
    CHECK(L.Cursor == 0, "Left past the start");

    /* Only printable ASCII goes in. */
    CHECK(!LineInsert(&L, '\t') && !LineInsert(&L, 0x7F) && !LineInsert(&L, 0), "a control character went in");
    CHECK(same(&L, "quet "), "a refused key changed the line");

    /* Full: 15 bytes and the zero; the 16th refused, in the middle too. */
    LineEnd(&L);
    typed(&L, "0123456789");
    CHECK(L.Length == 15 && same(&L, "quet 0123456789"), "filled to the buffer");
    CHECK(!LineInsert(&L, 'z'), "a byte past the buffer went in at the end");
    LineHome(&L);
    CHECK(!LineInsert(&L, 'z') && same(&L, "quet 0123456789"), "a byte past the buffer went in at the start");
    CHECK(Buffer[15] == 0, "the zero lost");

    /* A text longer than its buffer is cut, zero-ended. */
    char Small[4] = { 'a', 'b', 'c', 'd' };
    LineBegin(&L, Small, sizeof Small);
    CHECK(L.Length == 3 && Small[3] == 0 && L.Cursor == 3, "an unended text not cut to the buffer");

    /* The window: a field 5 cells wide shows at most 4 bytes before the
     * cursor, which has a cell of its own at the end. */
    set_bytes(Buffer, 0x55, sizeof Buffer);
    copy_bytes(Buffer, "abcdefghij", 11);
    LineBegin(&L, Buffer, sizeof Buffer);
    LineWindow(&L, 5);
    CHECK(L.Start == 6 && LineShown(&L, 5) == 4, "the end of a long line not shown");
    LineHome(&L); LineWindow(&L, 5);
    CHECK(L.Start == 0 && LineShown(&L, 5) == 5, "Home did not bring the window back");
    for (int I = 0; I < 4; I++) LineRight(&L);
    LineWindow(&L, 5);
    CHECK(L.Start == 0, "the window moved while the cursor was inside it");
    LineRight(&L); LineWindow(&L, 5);
    CHECK(L.Start == 1 && L.Cursor - L.Start == 4, "the window did not follow the cursor right");
    /* Back left, still inside the window: it stays (Start 1 shows the
     * cursor at 2); only past its left edge does it follow. */
    LineHome(&L); LineRight(&L); LineRight(&L); LineWindow(&L, 5);
    CHECK(L.Start == 1, "the window moved while the cursor was inside it");
    LineLeft(&L); LineLeft(&L); LineWindow(&L, 5);
    CHECK(L.Start == 0 && L.Cursor == 0, "the window did not follow the cursor left");
    /* Shortened: the window comes back so the field stays filled. */
    LineEnd(&L); LineWindow(&L, 5);
    for (int I = 0; I < 6; I++) LineBackspace(&L);
    LineWindow(&L, 5);
    CHECK(L.Start == 0 && same(&L, "abcd") && LineShown(&L, 5) == 4, "the window not brought back after a shorter line");
    /* Every cursor place, every width: the cursor always in the field. */
    set_bytes(Buffer, 0x55, sizeof Buffer);
    copy_bytes(Buffer, "abcdefghijklmn", 15);
    LineBegin(&L, Buffer, sizeof Buffer);
    int Kept = 1;
    for (uint32_t Width = 0; Width < 20; Width++) {
        for (uint32_t At = 0; At <= L.Length; At++) {
            L.Cursor = At;
            LineWindow(&L, Width);
            uint32_t Room = Width < 2 ? 0 : Width - 1;
            if (L.Start > L.Cursor || L.Cursor - L.Start > Room || L.Start > L.Length) Kept = 0;
        }
    }
    CHECK(Kept, "a cursor outside its field");

    /* menu-edit-2: the readline keys and Escape. */
    char Line[24];
    set_bytes(Line, 0x55, sizeof Line);
    copy_bytes(Line, "aslr=off  quiet x", 18);
    LineBegin(&L, Line, sizeof Line);
    CHECK(L.Saved == 0, "begun with a copy kept");
    CHECK(!LineRevert(&L) && same(&L, "aslr=off  quiet x"), "Escape with nothing kept changed the line");

    /* Ctrl+W: the spaces before the cursor, then the word - a word ends
     * at spaces only, so "aslr=off" goes whole. */
    CHECK(LineKillWord(&L) && same(&L, "aslr=off  quiet ") && L.Cursor == 16, "Ctrl+W at the end");
    CHECK(LineKillWord(&L) && same(&L, "aslr=off  ") && L.Cursor == 10, "Ctrl+W over a space");
    CHECK(LineKillWord(&L) && same(&L, "") && L.Cursor == 0, "Ctrl+W over two spaces and a=b");
    CHECK(!LineKillWord(&L), "Ctrl+W at the start took something");
    CHECK(Line[0] == 0, "Ctrl+W lost the zero");

    /* Ctrl+W in the middle: the rest of the line kept, moved down. */
    copy_bytes(Line, "one two three", 14);
    LineBegin(&L, Line, sizeof Line);
    L.Cursor = 7;   /* after "two" */
    CHECK(LineKillWord(&L) && same(&L, "one  three") && L.Cursor == 4, "Ctrl+W in the middle");
    L.Cursor = 2;   /* inside "one": only what is before the cursor */
    CHECK(LineKillWord(&L) && same(&L, "e  three") && L.Cursor == 0, "Ctrl+W inside a word");

    /* Ctrl+U: everything before the cursor; Ctrl+K: from it on. */
    copy_bytes(Line, "abc def", 8);
    LineBegin(&L, Line, sizeof Line);
    L.Cursor = 4;
    CHECK(LineKillStart(&L) && same(&L, "def") && L.Cursor == 0, "Ctrl+U in the middle");
    CHECK(!LineKillStart(&L) && same(&L, "def"), "Ctrl+U at the start took something");
    copy_bytes(Line, "abc def", 8);
    LineBegin(&L, Line, sizeof Line);
    L.Cursor = 3;
    CHECK(LineKillEnd(&L) && same(&L, "abc") && L.Cursor == 3, "Ctrl+K in the middle");
    CHECK(!LineKillEnd(&L) && same(&L, "abc"), "Ctrl+K at the end took something");
    L.Cursor = 0;
    CHECK(LineKillEnd(&L) && same(&L, "") && L.Cursor == 0, "Ctrl+K at the start");
    LineEnd(&L);
    CHECK(LineKillStart(&L) == 0, "Ctrl+U on an empty line");

    /* Escape: the line as LineSave kept it, cursor at the end, window
     * back at the start - after edits that made it longer and shorter. */
    char Saved[sizeof Line];
    set_bytes(Saved, 0x55, sizeof Saved);
    copy_bytes(Line, "selftest=quick", 15);
    LineBegin(&L, Line, sizeof Line);
    LineSave(&L, Saved);
    CHECK(L.Saved == Saved && Saved[14] == 0, "the copy not kept, zero-ended");
    CHECK(!LineRevert(&L), "Escape with nothing changed asked for a redraw");
    LineHome(&L);
    CHECK(LineRevert(&L) && L.Cursor == 14 && same(&L, "selftest=quick"), "Escape after a move: the cursor not back at the end");
    LineKillWord(&L);
    typed(&L, "aslr=off recovery x");
    LineWindow(&L, 5);
    CHECK(L.Start > 0, "the window did not move for a long line");
    CHECK(LineRevert(&L) && same(&L, "selftest=quick") && L.Cursor == 14 && L.Start == 0, "Escape after a longer line");
    LineHome(&L);
    LineKillEnd(&L);
    CHECK(LineRevert(&L) && same(&L, "selftest=quick") && L.Cursor == 14, "Escape after an emptied line");
    /* The text equal but for its last byte: not taken as the same. */
    LineBackspace(&L);
    typed(&L, "K");
    CHECK(LineRevert(&L) && same(&L, "selftest=quick"), "Escape missed a changed last byte");
    LineBackspace(&L);
    CHECK(LineRevert(&L) && same(&L, "selftest=quick"), "Escape missed a shorter line");
    typed(&L, "!");
    CHECK(LineRevert(&L) && same(&L, "selftest=quick"), "Escape missed a longer line");
    CHECK(Line[14] == 0, "Escape lost the zero");

    keys_tests();
    layout_tests();
}

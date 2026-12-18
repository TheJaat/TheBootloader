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
}

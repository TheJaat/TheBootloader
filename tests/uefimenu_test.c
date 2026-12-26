/* uefimenu_test.c - the UEFI loader's boot menu, menu.h, on a console
 * and a GOP of the test's own (TheTaaJ K133, k133-k106-2): menu.cfg's
 * parsing (its settings with more than one space, its control bytes),
 * and `columns N` - the text mode set for the menu, then the console's
 * mode and the GOP's put back after it, so the kernel is given the
 * firmware's screen, not the menu's. Built with -fshort-wchar, as the
 * loaders are (L"" strings are CHAR16). */

#include "harness.h"
#include "../src/boot/uefi/efi.h"

static EFI_SYSTEM_TABLE *ST;
static EFI_BOOT_SERVICES *BS;

static void Print(const CHAR16 *Text);
static void PrintDecimal(uint64_t Value);

#include "../src/boot/uefi/menu.h"

/* ---- the console: its text modes, what was said ---------------------- */

/* The modes OVMF's graphics console offers: 80 x 25, 80 x 50, 100 x 31. */
static const UINTN ModeColumns[] = { 80, 80, 100 };
static const UINTN ModeRows[] = { 25, 50, 31 };
static MENU_TEXT_MODE TextMode;

static char Said[4096];
static uint32_t SaidLength;
static int TextSets;          /* SetMode calls on the console */
static int TextSetFails;      /* the console refuses every SetMode */
static int TextSetFailsAfter; /* it refuses every SetMode after this many */
/* The GOP: mode 0 the firmware's, mode 1 the one the console's 100 x 31
 * mode wants. GopFollows: the console sets the GOP's mode for each of
 * its text modes (1 for mode 2, else 0); GopFollowsBack: also back to 0
 * - a console that does not leaves it for the loader to put back. */
static int HaveGop, GopFollows, GopFollowsBack, GopSets;
static EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE GopMode;
static EFI_GRAPHICS_OUTPUT_PROTOCOL Gop;

static EFI_STATUS EFIAPI FakeOutput(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This, CHAR16 *Text)
{
    (void)This;
    for (; *Text; Text++) {
        if (SaidLength + 1 < sizeof Said) Said[SaidLength++] = *Text < 0x100 ? (char)*Text : '#';
    }
    Said[SaidLength] = 0;
    return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI FakeQueryMode(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This, UINTN N, UINTN *Columns, UINTN *Rows)
{
    (void)This;
    if (N >= 3) return EFI_UNSUPPORTED;
    *Columns = ModeColumns[N];
    *Rows = ModeRows[N];
    return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI FakeSetMode(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This, UINTN N)
{
    (void)This;
    TextSets++;
    if (TextSetFails || N >= 3 || (TextSetFailsAfter && TextSets > TextSetFailsAfter)) return EFI_UNSUPPORTED;
    TextMode.Mode = (int32_t)N;
    if (GopFollows && (N == 2 || GopFollowsBack)) GopMode.Mode = N == 2 ? 1 : 0;
    return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI FakeGopSetMode(EFI_GRAPHICS_OUTPUT_PROTOCOL *This, uint32_t N)
{
    (void)This;
    GopSets++;
    if (N >= GopMode.MaxMode) return EFI_UNSUPPORTED;
    GopMode.Mode = N;
    return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI FakeLocateProtocol(EFI_GUID *Protocol, void *Registration, void **Interface)
{
    EFI_GUID Want = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;
    (void)Registration;
    const uint8_t *A = (const uint8_t *)Protocol, *B = (const uint8_t *)&Want;
    for (uint32_t N = 0; N < sizeof Want; N++) {
        if (A[N] != B[N]) return EFI_NOT_FOUND;
    }
    if (!HaveGop) return EFI_NOT_FOUND;
    *Interface = &Gop;
    return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI FakeStall(UINTN Microseconds)
{
    (void)Microseconds;
    return EFI_SUCCESS;
}

/* The keys: a script of characters, each a key stroke. */
static const char *Keys;
static EFI_STATUS EFIAPI FakeReadKey(EFI_SIMPLE_TEXT_INPUT_PROTOCOL *This, EFI_INPUT_KEY *Key)
{
    (void)This;
    if (!Keys || !*Keys) return EFI_NOT_FOUND;
    Key->ScanCode = 0;
    Key->UnicodeChar = (CHAR16)(unsigned char)*Keys++;
    return EFI_SUCCESS;
}

static EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL ConOut;
static EFI_SIMPLE_TEXT_INPUT_PROTOCOL ConIn;
static EFI_BOOT_SERVICES Services;
static EFI_SYSTEM_TABLE System;

static void Print(const CHAR16 *Text)
{
    ST->ConOut->OutputString(ST->ConOut, (CHAR16 *)Text);
}

static void PrintDecimal(uint64_t Value)
{
    CHAR16 Buffer[21];
    int i = 20;
    Buffer[i] = 0;
    do {
        Buffer[--i] = (CHAR16)(L'0' + (uint32_t)(Value % 10));
        Value /= 10;
    } while (Value);
    Print(&Buffer[i]);
}

/* A fresh firmware: the console in text mode `Mode`, the GOP in its
 * mode 0, nothing said. */
static void firmware(int32_t Mode, int WithGop, int Follows, int FollowsBack)
{
    ConOut.OutputString = FakeOutput;
    ConOut.QueryMode = (void *)FakeQueryMode;
    ConOut.SetMode = (void *)FakeSetMode;
    ConOut.EnableCursor = 0;
    TextMode.MaxMode = 3;
    TextMode.Mode = Mode;
    ConOut.Mode = &TextMode;
    ConIn.ReadKeyStroke = FakeReadKey;
    Services.Stall = FakeStall;
    Services.LocateProtocol = FakeLocateProtocol;
    System.ConOut = &ConOut;
    System.ConIn = &ConIn;
    System.BootServices = &Services;
    ST = &System;
    BS = &Services;
    GopMode.MaxMode = 2;
    GopMode.Mode = 0;
    Gop.SetMode = FakeGopSetMode;
    Gop.Mode = &GopMode;
    HaveGop = WithGop;
    GopFollows = Follows;
    GopFollowsBack = FollowsBack;
    GopSets = TextSets = TextSetFails = TextSetFailsAfter = 0;
    SaidLength = 0;
    Said[0] = 0;
}

static int contains(const char *Text, const char *Part)
{
    for (; *Text; Text++) {
        const char *A = Text, *B = Part;
        while (*B && *A == *B) {
            A++;
            B++;
        }
        if (!*B) return 1;
    }
    return 0;
}

static int same(const char *A, const char *B)
{
    while (*A && *A == *B) {
        A++;
        B++;
    }
    return *A == *B;
}

static uint32_t length(const char *A)
{
    uint32_t N = 0;
    while (A[N]) N++;
    return N;
}

static int has_control_bytes(const char *Text)
{
    for (; *Text; Text++) {
        unsigned char C = (unsigned char)*Text;
        if (C == 0x1B || C == 0x7F || C == '\b' || C >= 0x80) return 1;
    }
    return 0;
}

static void parse_tests(void)
{
    MenuEntry E[MENU_ENTRIES];
    int Timeout = 3, Columns = 0;

    /* Settings with more than one space, or a tab, before the number. */
    const char *Two = "columns  40\ntimeout   5\nentry A | a |\n";
    CHECK(MenuParse(Two, length(Two), E, &Timeout, &Columns) == 1, "a menu with spaced settings lost its entry");
    CHECK(Columns == 40, "\"columns  40\" (two spaces) not read");
    CHECK(Timeout == 5, "\"timeout   5\" (three spaces) not read");
    Columns = 0;
    MenuParse("columns\t100\n", 12, E, &Timeout, &Columns);
    CHECK(Columns == 100, "\"columns<tab>100\" not read");
    Columns = 7;
    MenuParse("columns40\n", 10, E, &Timeout, &Columns);
    CHECK(Columns == 7, "\"columns40\" (no space) taken as a setting");
    MenuParse("columns 999\n", 12, E, &Timeout, &Columns);
    CHECK(Columns == 0, "columns over 255 not taken as none");
    Timeout = 3;
    MenuParse("timeout 99999999999999999999\n", 29, E, &Timeout, &Columns);
    CHECK(Timeout == 60, "a timeout too long for an int not cut to 60");
    Timeout = 3;
    MenuParse("timeout 2147483648\n", 19, E, &Timeout, &Columns);
    CHECK(Timeout == 60, "a timeout of 2^31 (an int's overflow to negative) not cut to 60");

    /* Control bytes are not drawn as they are: an Escape in a name would
     * start a terminal's sequence on the serial console. */
    const char Bad[] = "entry Bad\x1b[2Jname\x7f | \\kernel\\kernel.elf | quiet\x08\x08x\tdebug\xc3\xa9\n";
    CHECK(MenuParse(Bad, sizeof Bad - 1, E, &Timeout, &Columns) == 1, "an entry with control bytes lost");
    CHECK(same(E[0].Name, "Bad?[2Jname?"), "Escape and DEL in a name kept as they are");
    CHECK(same(E[0].CommandLine, "quiet??x debug??"), "backspaces, a tab or bytes over 0x7E in a command line not made printable");
    CHECK(E[0].Path[0] == L'\\' && E[0].Path[1] == L'k', "the path of an entry with control bytes elsewhere changed");

    /* And through the menu, nothing of them reaches the console. */
    firmware(0, 1, 1, 1);
    Keys = "1";
    CHECK(MenuChoose(E, 1, 1, 0) == 0, "the entry with control bytes not chosen");
    CHECK(!has_control_bytes(Said), "a control byte from menu.cfg said on the console");
    CHECK(contains(Said, "1. Bad?[2Jname? (quiet?" "?x debug?" "?)"), "the entry not listed with its bytes made printable");
    /* main.c's "booting NAME" line. */
    SaidLength = 0;
    PrintAscii(E[0].Name);
    CHECK(same(Said, "Bad?[2Jname?"), "the booting line's name not said as parsed");
}

static void columns_tests(void)
{
    MenuEntry E[2];
    int Timeout = 3, Columns = 0;
    const char *Menu = "entry A | a | one\nentry B | b | two\n";
    MenuParse(Menu, length(Menu), E, &Timeout, &Columns);

    /* No `columns`: nothing set, nothing put back. */
    firmware(0, 1, 1, 1);
    Keys = "2";
    CHECK(MenuChoose(E, 2, 1, 0) == 1, "2 did not choose the second");
    CHECK(TextSets == 0 && GopSets == 0 && !contains(Said, "put back"), "with no columns line, a mode set or put back");

    /* `columns 80` on 80: nothing set. */
    firmware(0, 1, 1, 1);
    Keys = "1";
    MenuChoose(E, 2, 1, 80);
    CHECK(TextSets == 0 && !contains(Said, "put back"), "columns 80 on an 80-column console set a mode");

    /* `columns 100`, a console that sets the GOP both ways: the text mode
     * put back, which puts the GOP back itself. */
    firmware(0, 1, 1, 1);
    Keys = "1";
    MenuChoose(E, 2, 1, 100);
    CHECK(TextSets == 2 && TextMode.Mode == 0, "columns 100: the console's mode 0 not set again after the menu");
    CHECK(GopMode.Mode == 0 && GopSets == 0, "columns 100: the GOP set by the loader though the console put it back");
    CHECK(contains(Said, "  the console's mode put back: 80 columns\r\n"), "columns 100: the mode put back not said");
    CHECK(!contains(Said, "screen's mode"), "columns 100: the screen's mode said put back though the console did");

    /* A console that leaves the GOP at the 100-column mode's resolution:
     * the loader puts the firmware's back. */
    firmware(0, 1, 1, 0);
    Keys = "1";
    MenuChoose(E, 2, 1, 100);
    CHECK(TextMode.Mode == 0, "columns 100, GOP left: the text mode not put back");
    CHECK(GopMode.Mode == 0 && GopSets == 1, "columns 100, GOP left: the GOP's own mode not put back");
    CHECK(contains(Said, "  the screen's mode put back\r\n"), "columns 100, GOP left: the screen's mode put back not said");

    /* The firmware's GOP mode was 1 (its own choice), and the console
     * sets mode 0 with its 80-column mode: the loader puts 1 back - the
     * mode from before the menu, not the console's idea. */
    firmware(0, 1, 1, 1);
    GopMode.Mode = 1;
    Keys = "1";
    MenuChoose(E, 2, 1, 100);
    CHECK(GopMode.Mode == 1 && GopSets == 1, "the firmware's own GOP mode 1 not put back after the menu");

    /* The menu's own console was 80 x 50: that one again, not mode 0. */
    firmware(1, 1, 1, 1);
    Keys = "1";
    MenuChoose(E, 2, 1, 100);
    CHECK(TextMode.Mode == 1, "from mode 1, columns 100 put back mode 0, not the console's own");

    /* No GOP at all (a serial console): the text mode still put back. */
    firmware(0, 0, 0, 0);
    Keys = "1";
    MenuChoose(E, 2, 1, 100);
    CHECK(TextMode.Mode == 0 && GopSets == 0, "with no GOP, the text mode not put back");

    /* No mode that wide: said, nothing set, nothing to put back. */
    firmware(0, 1, 1, 1);
    Keys = "1";
    MenuChoose(E, 2, 1, 132);
    CHECK(contains(Said, "no console mode 132 columns wide"), "columns 132: no such mode not said");
    CHECK(TextSets == 0 && GopSets == 0 && !contains(Said, "put back"), "columns 132: a mode set or put back though none was 132 wide");

    /* A console that refuses SetMode: no mode changed, so none put back. */
    firmware(0, 1, 1, 1);
    TextSetFails = 1;
    Keys = "1";
    MenuChoose(E, 2, 1, 100);
    CHECK(!contains(Said, "put back") && GopSets == 0, "a refused SetMode put a mode back");

    /* The menu's mode set, then putting the console's back refused: said
     * so, and not also "put back: N columns" (k133-k106-2's review); the
     * GOP, left at the menu's resolution, still put back. */
    firmware(0, 1, 1, 0);
    TextSetFailsAfter = 1;
    Keys = "1";
    MenuChoose(E, 2, 1, 100);
    CHECK(TextSets == 2 && TextMode.Mode == 2, "the refused put-back not tried, or the mode changed anyway");
    CHECK(contains(Said, "  the console's mode could not be put back\r\n"), "a refused put-back not said");
    CHECK(!contains(Said, "the console's mode put back:"), "a refused put-back still said put back");
    CHECK(GopMode.Mode == 0 && contains(Said, "  the screen's mode put back\r\n"), "with the text mode refused, the GOP not put back");
}

void uefimenu_tests(void)
{
    parse_tests();
    columns_tests();
}

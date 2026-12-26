/* bootmenu_test.c - the BIOS loader's boot menu (TheTaaJ K133,
 * k133-bios-1): headers/boot/bootmenu.h's parsing, paths, command lines,
 * and the choice made from keys - scripted here, with the ticks each
 * wait was given recorded, as stage 2's bios_wait_key would be asked. */

#include "harness.h"
#include <boot/bootmenu.h>
#include <boot/textsize.h>

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static uint32_t length(const char *a)
{
    uint32_t n = 0;
    while (a[n]) n++;
    return n;
}

/* A script of keys: each a key, or BOOTMENU_NO_KEY for a wait that ran
 * out; what was said, joined; the ticks of each wait. */
typedef struct {
    const int *keys;
    int count, next;
    char said[16384];
    uint32_t said_length;
    uint32_t waits[32];
    int wait_count;
} Script;

static int script_key(void *context, uint32_t ticks)
{
    Script *s = context;
    if (s->wait_count < 32) s->waits[s->wait_count++] = ticks;
    /* Past the script's end: a key nobody pressed - the test is wrong. */
    if (s->next >= s->count) return '\r';
    return s->keys[s->next++];
}

static void script_say(void *context, const char *text)
{
    Script *s = context;
    while (*text && s->said_length + 1 < sizeof s->said) s->said[s->said_length++] = *text++;
    s->said[s->said_length] = 0;
}

static int contains(const char *text, const char *part)
{
    for (; *text; text++) {
        const char *a = text, *b = part;
        while (*b && *a == *b) {
            a++;
            b++;
        }
        if (!*b) return 1;
    }
    return 0;
}

static const char Menu[] =
    "# the boot menu test\r\n"
    "timeout 2\n"
    "entry TheTaaJ | \\kernel\\kernel.elf |\n"
    "entry  Recovery  |  \\kernel\\kernel.elf  |  recovery  \n"
    "entry Missing | \\kernel\\nothere.elf\n"
    "entry No path | |\n"
    "entry no bar\n"
    "nonsense line\n"
    "entry Default | default | quiet\n";

static void parse_tests(void)
{
    BootMenuEntry e[BOOTMENU_ENTRIES];
    int timeout = 3, columns = 0;
    int n = BootMenuParse(Menu, sizeof Menu - 1, e, &timeout, &columns);
    CHECK(n == 4, "menu.cfg's four readable entries not read (no path, no bar and nonsense skipped)");
    CHECK(timeout == 2, "the timeout not read");
    CHECK(same(e[0].Name, "TheTaaJ") && same(e[0].Path, "\\kernel\\kernel.elf") && e[0].CommandLine[0] == 0, "the first entry not read as written");
    CHECK(same(e[1].Name, "Recovery") && same(e[1].CommandLine, "recovery"), "the spaces round an entry's fields not taken off");
    CHECK(same(e[2].Path, "\\kernel\\nothere.elf") && e[2].CommandLine[0] == 0, "an entry with no second bar not read");
    CHECK(same(e[3].Path, "default") && BootMenuIsDefault(e[3].Path) && !BootMenuIsDefault(e[0].Path), "\"default\" not known");
    CHECK(!BootMenuIsDefault("defaults") && !BootMenuIsDefault("defaul"), "a path only like \"default\" taken for it");

    /* No timeout line: the caller's stays; one over 60 is 60; a huge one
     * does not overflow into something small. */
    timeout = 3;
    BootMenuParse("entry A | a |\n", 14, e, &timeout, &columns);
    CHECK(timeout == 3, "the timeout changed with no timeout line");
    BootMenuParse("timeout 99\n", 11, e, &timeout, &columns);
    CHECK(timeout == 60, "a timeout over 60 not cut to 60");
    BootMenuParse("timeout 99999999999999999999\n", 29, e, &timeout, &columns);
    CHECK(timeout == 60, "a huge timeout not cut to 60");

    /* At most nine entries; long fields cut, zero-ended. */
    static char many[16 * 32];
    uint32_t at = 0;
    for (int i = 0; i < 12; i++) {
        const char *line = "entry E | p |\n";
        for (uint32_t k = 0; line[k]; k++) many[at++] = line[k];
    }
    CHECK(BootMenuParse(many, at, e, &timeout, &columns) == BOOTMENU_ENTRIES, "more than nine entries kept");
    static char longline[400];
    at = 0;
    for (const char *p = "entry "; *p; p++) longline[at++] = *p;
    for (int i = 0; i < 100; i++) longline[at++] = 'n';
    longline[at++] = '|';
    for (int i = 0; i < 120; i++) longline[at++] = 'p';
    longline[at++] = '|';
    for (int i = 0; i < 150; i++) longline[at++] = 'c';
    int count = BootMenuParse(longline, at, e, &timeout, &columns);
    CHECK(count == 1 && length(e[0].Name) == 47 && length(e[0].Path) == 95, "a long name or path not cut to fit");
    /* The whole line is cut at 255 first: what is left of the command
     * line after the name and path, still under its 127. */
    CHECK(length(e[0].CommandLine) < 128, "a long command line not cut to fit");
}

static void path_tests(void)
{
    char out[96];
    CHECK(BootMenuVolumePath("\\kernel\\kernel.elf", 0, out, sizeof out) && same(out, "kernel/kernel.elf"), "a FAT path not made from menu.cfg's");
    CHECK(BootMenuVolumePath("\\kernel\\nothere.elf", 1, out, sizeof out) && same(out, "KERNEL/NOTHERE.ELF"), "an ISO 9660 path not made upper case");
    CHECK(BootMenuVolumePath("kernel/kernel-b.elf", 0, out, sizeof out) && same(out, "kernel/kernel-b.elf"), "a path already the volume's changed");
    CHECK(!BootMenuVolumePath("\\", 0, out, sizeof out), "an empty path taken");
    char small[8];
    CHECK(!BootMenuVolumePath("\\kernel\\kernel.elf", 0, small, sizeof small), "a path too long for the room taken");
}

static void command_line_tests(void)
{
    char out[BOOTMENU_LINE];
    BootMenuCommandLine("", 0, out, sizeof out);
    CHECK(out[0] == 0, "no line and no slot: not empty");
    BootMenuCommandLine("recovery", 0, out, sizeof out);
    CHECK(same(out, "recovery"), "an entry's line not given as it is");
    BootMenuCommandLine("", 'b', out, sizeof out);
    CHECK(same(out, "slot=b"), "A/B's slot alone not \"slot=b\"");
    BootMenuCommandLine("recovery debug", 'a', out, sizeof out);
    CHECK(same(out, "recovery debug slot=a"), "the slot not last, after the entry's line, as the UEFI loader puts it");
    /* The longest line an entry can have, and a slot: all of it fits. */
    char longest[128];
    for (int i = 0; i < 127; i++) longest[i] = 'x';
    longest[127] = 0;
    BootMenuCommandLine(longest, 'a', out, sizeof out);
    CHECK(length(out) == 127 + 7 && same(out + 127, " slot=a"), "the longest line and its slot do not both fit");
    /* A room too small: the line cut, the slot kept whole. */
    char small[16];
    BootMenuCommandLine(longest, 'b', small, sizeof small);
    CHECK(length(small) == 15 && same(small + 8, " slot=b"), "the slot not kept whole in a small room");
}

static void choose_tests(void)
{
    BootMenuEntry e[BOOTMENU_ENTRIES];
    int timeout = 3, columns = 0;
    int n = BootMenuParse(Menu, sizeof Menu - 1, e, &timeout, &columns);

    /* No key: the first, after the timeout - one wait of 2 s in ticks. */
    static const int none[] = { BOOTMENU_NO_KEY };
    Script s = { none, 1 };
    CHECK(BootMenuChoose(e, n, 2, 80, script_key, script_say, &s) == 0, "with no key the first entry not chosen");
    CHECK(s.wait_count == 1 && s.waits[0] == 36, "the timeout not waited as 2 s of the BIOS's ticks (36)");
    CHECK(contains(s.said, "  1. TheTaaJ\n") && contains(s.said, "  2. Recovery (recovery)\n"), "the entries not listed as the UEFI loader lists them");
    CHECK(contains(s.said, "Choose 1-4, Enter for 1, e to edit one; 1 boots in 2 s\n"), "the prompt not said as the UEFI loader says it");

    /* A number: that entry. Enter: the first. */
    static const int two[] = { '2' };
    s = (Script){ two, 1 };
    CHECK(BootMenuChoose(e, n, 2, 80, script_key, script_say, &s) == 1, "2 typed: the second entry not chosen");
    static const int enter[] = { '\r' };
    s = (Script){ enter, 1 };
    CHECK(BootMenuChoose(e, n, 2, 80, script_key, script_say, &s) == 0, "Enter: the first entry not chosen");

    /* A number past the entries, then another key: the countdown stops
     * - every wait after is for ever - and a later number chooses. */
    static const int stop[] = { '9', 'x', '3' };
    s = (Script){ stop, 3 };
    CHECK(BootMenuChoose(e, n, 2, 80, script_key, script_say, &s) == 2, "after other keys, 3 did not choose the third");
    CHECK(s.wait_count == 3 && s.waits[0] == 36 && s.waits[1] == BOOTMENU_FOREVER && s.waits[2] == BOOTMENU_FOREVER, "a key that was no choice did not stop the countdown");

    /* A timeout of 0: only a look; then the first. */
    s = (Script){ none, 1 };
    CHECK(BootMenuChoose(e, n, 0, 80, script_key, script_say, &s) == 0 && s.waits[0] == 0, "a timeout of 0 not a look and the first");

    /* e, 2, " debug", a mistake taken back, Enter: the second entry,
     * its line edited - as uefi-menu-test.sh's fourth boot types. */
    static const int edit[] = { 'e', '7', '2', ' ', 'd', 'e', 'b', 'u', 'g', 'z', 8, '\r' };
    s = (Script){ edit, sizeof edit / sizeof edit[0] };
    CHECK(BootMenuChoose(e, n, 2, 80, script_key, script_say, &s) == 1, "e 2: the second entry not chosen");
    CHECK(same(e[1].CommandLine, "recovery debug"), "the edited line not \"recovery debug\"");
    CHECK(contains(s.said, "Edit which? 1-4\n") && contains(s.said, "\r  command line: recovery debugz ") && contains(s.said, "\r  command line: recovery debug  "),
          "the edit not drawn as typed, Backspace taken back");
    CHECK(contains(s.said, "\n" LINE_EDIT_HELP "\n"), "the editor's help not said whole on 80 columns, as the UEFI loader says it");

    /* Backspace past the start, and keys that are not text: nothing. */
    BootMenuEntry one = { "One", "\\k", "a" };
    static const int bs[] = { 'e', '1', 8, 8, 8, 0, 0x7F, 'b', '\r' };
    s = (Script){ bs, sizeof bs / sizeof bs[0] };
    CHECK(BootMenuChoose(&one, 1, 2, 80, script_key, script_say, &s) == 0 && same(one.CommandLine, "b"), "Backspace past the start or a key that is no text changed the line wrongly");

    /* A full line takes no more. */
    BootMenuEntry full = { "Full", "\\k", "" };
    for (int i = 0; i < 127; i++) full.CommandLine[i] = 'y';
    full.CommandLine[127] = 0;
    static const int more[] = { 'e', '1', 'z', 'z', '\r' };
    s = (Script){ more, sizeof more / sizeof more[0] };
    BootMenuChoose(&full, 1, 2, 80, script_key, script_say, &s);
    CHECK(length(full.CommandLine) == 127 && full.CommandLine[126] == 'y', "a full command line took more keys");
}

/* A console Width cells wide, as the loaders' are: the said text run
 * through it - "\r" to the row's start, "\b" one left, "\n" a new row -
 * 1 if nothing was ever written in its last column, or past it (where
 * the console would wrap on its own and the editor's "\b"s would no
 * longer reach their row). */
static int fits(const char *said, uint32_t width)
{
    uint32_t column = 0;
    for (; *said; said++) {
        if (*said == '\r' || *said == '\n') column = 0;
        else if (*said == '\b') { if (column > 0) column--; }
        else if (++column > width - 1) return 0;
    }
    return 1;
}

/* An edit through BootMenuChoose: "e 1", KEYS (BootMenuKey's, ended by
 * Enter), on a console COLUMNS wide; the entry's line after. */
static Script edit_script;
static const char *edited(const char *line, const int *keys, int count, uint32_t columns)
{
    static BootMenuEntry one;
    static int all[64];
    BootMenuEntry e = { "One", "\\k", "" };
    uint32_t n = 0;
    while (line[n] && n < 127) { e.CommandLine[n] = line[n]; n++; }
    e.CommandLine[n] = 0;
    one = e;
    all[0] = 'e';
    all[1] = '1';
    for (int i = 0; i < count && i < 61; i++) all[2 + i] = keys[i];
    all[2 + count] = '\r';
    edit_script = (Script){ all, count + 3 };
    BootMenuChoose(&one, 1, 2, columns, script_key, script_say, &edit_script);
    return one.CommandLine;
}

#define KEYS(...) (const int[]){ __VA_ARGS__ }, (int)(sizeof (const int[]){ __VA_ARGS__ } / sizeof(int))
#define LEFT   (BOOTMENU_SCAN | BOOTMENU_SCAN_LEFT)
#define RIGHT  (BOOTMENU_SCAN | BOOTMENU_SCAN_RIGHT)
#define HOME   (BOOTMENU_SCAN | BOOTMENU_SCAN_HOME)
#define END    (BOOTMENU_SCAN | BOOTMENU_SCAN_END)
#define DELETE (BOOTMENU_SCAN | BOOTMENU_SCAN_DELETE)

/* k133-k106-1: the BIOS editor on lineedit.h - every key the UEFI
 * editor has, as int 16h gives them - and the menu laid out by the
 * console's width. */
static void editor_tests(void)
{
    /* int 16h's AX: the ASCII, or for none (AL 0, or 0xE0 for a grey
     * key) BOOTMENU_SCAN and the scan code. */
    CHECK(BootMenuBiosKey(0x1C0D) == '\r' && BootMenuBiosKey(0x0E08) == 8 && BootMenuBiosKey(0x011B) == 0x1B, "Enter, Backspace or Escape not their ASCII");
    CHECK(BootMenuBiosKey(0x1117) == LINE_CTRL_W && BootMenuBiosKey(0x1E01) == LINE_CTRL_A, "Ctrl+W or Ctrl+A not 0x17 or 0x01");
    CHECK(BootMenuBiosKey(0x4B00) == LEFT && BootMenuBiosKey(0x4BE0) == LEFT && BootMenuBiosKey(0x53E0) == DELETE, "an arrow or Delete (AL 0 or 0xE0) not its scan code");
    CHECK(BootMenuBiosKey(0x0231) == '1', "a number key not its ASCII");
    CHECK(BootMenuLineKey(LEFT) == LINE_KEY_LEFT && BootMenuLineKey(RIGHT) == LINE_KEY_RIGHT && BootMenuLineKey(HOME) == LINE_KEY_HOME
          && BootMenuLineKey(END) == LINE_KEY_END && BootMenuLineKey(DELETE) == LINE_KEY_DELETE, "a scan code not its editor key");
    CHECK(BootMenuLineKey(BOOTMENU_SCAN | 0x3B) == 0 && BootMenuLineKey('a') == 'a', "F1 not nothing, or a letter changed");

    /* uefi-menu-test.sh's boots 5-11, key for key, on "recovery". */
    CHECK(same(edited("recovery", KEYS(LINE_CTRL_W, 'q', 'u', 'i', 'e', 't'), 80), "quiet"), "Ctrl+W, typed");
    CHECK(same(edited("recovery", KEYS(' ', 'd', 'e', 'b', 'u', 'g', 0x1B, ' ', 'x'), 80), "recovery x"), "Escape gave the line back");
    CHECK(same(edited("recovery", KEYS(LINE_CTRL_A, 's', 'a', 'f', 'e', ' ', LINE_CTRL_E, ' ', 'o', 'n', 'e'), 80), "safe recovery one"), "Ctrl+A, Ctrl+E");
    CHECK(same(edited("recovery", KEYS(LEFT, LEFT, LEFT, LEFT, LINE_CTRL_K), 80), "reco"), "four Left, Ctrl+K");
    CHECK(same(edited("recovery", KEYS(LEFT, LEFT, LINE_CTRL_U), 80), "ry"), "two Left, Ctrl+U");
    CHECK(same(edited("recovery", KEYS(HOME, 'x', END, 'z', LEFT, DELETE), 80), "xrecovery"), "Home, End, Left, Delete");
    CHECK(same(edited("recovery", KEYS(LINE_CTRL_U), 80), ""), "Ctrl+U at the end did not empty the line");
    CHECK(same(edited("ab", KEYS(LEFT, LEFT, RIGHT, 'X'), 80), "aXb"), "Right");
    /* A wait that runs out while editing (none should; for ever) is no key. */
    CHECK(same(edited("ab", KEYS(BOOTMENU_NO_KEY, 'c'), 80), "abc"), "a wait with no key taken as a key");
    /* The cursor drawn where it is: after "ab" on 80 columns, the field
     * (63) less the two bytes before it - 61 steps back. */
    edited("ab", KEYS(LEFT), 80);
    CHECK(contains(edit_script.said, "\r  command line: ab"), "the line not drawn after the prompt");

    /* On 40 columns: the field 23 cells, the help wrapped, nothing in
     * the last column - the editor's rows included. */
    BootMenuEntry e[BOOTMENU_ENTRIES];
    int timeout = 3, columns = 0;
    int n = BootMenuParse(Menu, sizeof Menu - 1, e, &timeout, &columns);
    static const int edit[] = { 'e', '2', ' ', 'a', 's', 'l', 'r', '=', 'o', 'f', 'f', ' ', 'm', 'o', 'r', 'e', ' ', 'o', 'p', 't', 'i', 'o', 'n', 's', '\r' };
    Script s = { edit, sizeof edit / sizeof edit[0] };
    CHECK(BootMenuChoose(e, n, 2, 40, script_key, script_say, &s) == 1, "on 40 columns, e 2 did not choose the second");
    CHECK(same(e[1].CommandLine, "recovery aslr=off more options"), "on 40 columns, the line not edited whole");
    CHECK(fits(s.said, 40), "on 40 columns, something written in the last column or past it");
    CHECK(contains(s.said, "Choose 1-4, Enter for 1, e to edit one;\n1 boots in 2 s\n"), "on 40 columns, the prompt not wrapped at a word");
    CHECK(contains(s.said, "\n  Enter boots, Esc undoes all, Ctrl+A/E\n  home/end, Ctrl+U/K/W del\n  start/end/word\n"),
          "on 40 columns, the help not wrapped at its words");
    /* The last draw: the window's last 22 bytes and the cursor's cell. */
    CHECK(contains(s.said, "\r  command line:  aslr=off more options \b\n"),
          "on 40 columns, the field not 23 cells with the line's end shown");
    /* And on 132: the field 115 cells, the help on one row. */
    BootMenuParse(Menu, sizeof Menu - 1, e, &timeout, &columns);
    s = (Script){ edit, sizeof edit / sizeof edit[0] };
    BootMenuChoose(e, n, 2, 132, script_key, script_say, &s);
    CHECK(fits(s.said, 132) && !fits(s.said, 120), "on 132 columns, the field not to the next-to-last column");
    CHECK(contains(s.said, "\n" LINE_EDIT_HELP "\n"), "on 132 columns, the help not on one row");

    /* An entry's line longer than the row: wrapped, the rest indented
     * under its name. */
    BootMenuEntry wide = { "Recovery with options", "\\k", "recovery aslr=off nosmp" };
    s = (Script){ (const int[]){ '1' }, 1 };
    BootMenuChoose(&wide, 1, 2, 40, script_key, script_say, &s);
    CHECK(contains(s.said, "\n  1. Recovery with options (recovery\n     aslr=off nosmp)\n"), "a long entry not wrapped under its name");
    CHECK(fits(s.said, 40), "a long entry written in the last column");

    /* menu.cfg's `columns`. */
    columns = 0;
    BootMenuParse("columns 40\nentry A | a |\n", 25, e, &timeout, &columns);
    CHECK(columns == 40, "columns 40 not read");
    BootMenuParse("columns 999\n", 12, e, &timeout, &columns);
    CHECK(columns == 0, "columns over 255 not taken as none");
    columns = 132;
    BootMenuParse("entry A | a |\n", 14, e, &timeout, &columns);
    CHECK(columns == 132, "columns changed with no columns line");
}

/* k133-k106-2: settings with more than one space; control bytes in
 * menu.cfg made printable before anything draws them. */
static void review_tests(void)
{
    BootMenuEntry e[BOOTMENU_ENTRIES];
    int timeout = 3, columns = 0;
    const char *two = "columns  40\ntimeout   5\nentry A | a |\n";
    CHECK(BootMenuParse(two, length(two), e, &timeout, &columns) == 1, "a menu with spaced settings lost its entry");
    CHECK(columns == 40, "\"columns  40\" (two spaces) not read");
    CHECK(timeout == 5, "\"timeout   5\" (three spaces) not read");
    columns = 0;
    BootMenuParse("columns\t40\n", 11, e, &timeout, &columns);
    CHECK(columns == 40, "\"columns<tab>40\" not read");
    columns = 7;
    BootMenuParse("columns40\n", 10, e, &timeout, &columns);
    CHECK(columns == 7, "\"columns40\" (no space) taken as a setting");

    const char bad[] = "entry Bad\x1b[2Jname\x7f | \\kernel\\kernel.elf | quiet\x08\x08x\tdebug\xc3\xa9\n";
    CHECK(BootMenuParse(bad, sizeof bad - 1, e, &timeout, &columns) == 1, "an entry with control bytes lost");
    CHECK(same(e[0].Name, "Bad?[2Jname?"), "Escape and DEL in a name kept as they are");
    CHECK(same(e[0].CommandLine, "quiet??x debug??"), "backspaces, a tab or bytes over 0x7E in a command line not made printable");
    CHECK(same(e[0].Path, "\\kernel\\kernel.elf"), "the path of an entry with control bytes elsewhere changed");
    static const int one[] = { '1' };
    Script s = { one, 1 };
    CHECK(BootMenuChoose(e, 1, 2, 80, script_key, script_say, &s) == 0, "the entry with control bytes not chosen");
    int clean = 1;
    for (const char *p = s.said; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == 0x1B || c == 0x7F || c == 8 || c >= 0x80) clean = 0;
    }
    CHECK(clean, "a control byte from menu.cfg said on the screen");

    /* Stage 2's screen size (textsize.h): the BIOS's counts, cut to the
     * 32 KiB of text memory. */
    int c, r;
    TextSize(80, 24, &c, &r);
    CHECK(c == 80 && r == 25, "mode 3's 80 x 25 not taken as the BIOS says it");
    TextSize(40, 24, &c, &r);
    CHECK(c == 40 && r == 25, "mode 1's 40 x 25 not taken");
    TextSize(80, 49, &c, &r);
    CHECK(c == 80 && r == 50, "80 x 50 not taken");
    TextSize(255, 99, &c, &r);
    CHECK(c == 255 && c * r <= TEXTSIZE_CELLS && (r + 1) * c > TEXTSIZE_CELLS, "255 x 100 not cut to the rows 32 KiB holds");
    TextSize(132, 59, &c, &r);
    CHECK(c == 132 && r == 60, "132 x 60 (15,840 cells) cut though it fits");
    TextSize(200, 99, &c, &r);
    CHECK(c == 200 && r == 81, "200 x 100 not cut to 81 rows");
    TextSize(0, 0, &c, &r);
    CHECK(c == 80 && r == 25, "a BIOS that says nothing not taken as 80 x 25");
    TextSize(1000, 200, &c, &r);
    CHECK(c == 80 && r == 25, "counts out of range not taken as 80 x 25");
}

/* k225-rest-2's third review: a token's value never shown, in the
 * listing and by MaskToken itself. */
static void mask_tests(void)
{
    char out[128];
    MaskToken("netdebug=10.0.2.15,10.0.2.2:6666,token=00112233445566778899aabbccddeeff", out, sizeof out);
    CHECK(same(out, "netdebug=10.0.2.15,10.0.2.2:6666,token=(hidden)"), "the token's value hidden");
    MaskToken("recovery netdebug=1.2.3.4,token=aa,5.6.7.8 token=bb\ttoken=cc", out, sizeof out);
    CHECK(same(out, "recovery netdebug=1.2.3.4,token=(hidden),5.6.7.8 token=(hidden)\ttoken=(hidden)"), "every token, up to a comma, space or tab");
    MaskToken("recovery slot=a", out, sizeof out);
    CHECK(same(out, "recovery slot=a"), "a line with none as it was");
    MaskToken("token= x", out, sizeof out);
    CHECK(same(out, "token= x"), "an empty value: nothing to hide");
    MaskToken("a token=0011223344556677", out, 12);
    CHECK(same(out, "a token=(hi") && length(out) == 11, "cut to the room given, zero-ended");
    MaskToken("x", out, 0);

    /* The listing itself. */
    BootMenuEntry e[1];
    int timeout = 0;
    const char *cfg = "timeout 0\nentry TheTaaJ | default | netdebug=10.0.2.15,10.0.2.2,token=0011223344556677\n";
    int columns = 0;
    CHECK(BootMenuParse(cfg, length(cfg), e, &timeout, &columns) == 1, "the entry read");
    static const int keys[] = { BOOTMENU_NO_KEY };
    Script s = { keys, 1, 0, {0}, 0, {0}, 0 };
    BootMenuChoose(e, 1, timeout, 80, script_key, script_say, &s);
    CHECK(contains(s.said, "token=(hidden))"), "the menu lists the line with the token hidden");
    CHECK(!contains(s.said, "0011223344556677"), "the token's value is not said");
    CHECK(same(e[0].CommandLine, "netdebug=10.0.2.15,10.0.2.2,token=0011223344556677"), "the kernel still gets it whole");
}

void bootmenu_tests(void)
{
    parse_tests();
    path_tests();
    command_line_tests();
    choose_tests();
    editor_tests();
    review_tests();
    mask_tests();
}

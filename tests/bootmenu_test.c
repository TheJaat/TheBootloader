/* bootmenu_test.c - the BIOS loader's boot menu (TheTaaJ K133,
 * k133-bios-1): headers/boot/bootmenu.h's parsing, paths, command lines,
 * and the choice made from keys - scripted here, with the ticks each
 * wait was given recorded, as stage 2's bios_wait_key would be asked. */

#include "harness.h"
#include <boot/bootmenu.h>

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
    char said[2048];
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
    int timeout = 3;
    int n = BootMenuParse(Menu, sizeof Menu - 1, e, &timeout);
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
    BootMenuParse("entry A | a |\n", 14, e, &timeout);
    CHECK(timeout == 3, "the timeout changed with no timeout line");
    BootMenuParse("timeout 99\n", 11, e, &timeout);
    CHECK(timeout == 60, "a timeout over 60 not cut to 60");
    BootMenuParse("timeout 99999999999999999999\n", 29, e, &timeout);
    CHECK(timeout == 60, "a huge timeout not cut to 60");

    /* At most nine entries; long fields cut, zero-ended. */
    static char many[16 * 32];
    uint32_t at = 0;
    for (int i = 0; i < 12; i++) {
        const char *line = "entry E | p |\n";
        for (uint32_t k = 0; line[k]; k++) many[at++] = line[k];
    }
    CHECK(BootMenuParse(many, at, e, &timeout) == BOOTMENU_ENTRIES, "more than nine entries kept");
    static char longline[400];
    at = 0;
    for (const char *p = "entry "; *p; p++) longline[at++] = *p;
    for (int i = 0; i < 100; i++) longline[at++] = 'n';
    longline[at++] = '|';
    for (int i = 0; i < 120; i++) longline[at++] = 'p';
    longline[at++] = '|';
    for (int i = 0; i < 150; i++) longline[at++] = 'c';
    int count = BootMenuParse(longline, at, e, &timeout);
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
    int timeout = 3;
    int n = BootMenuParse(Menu, sizeof Menu - 1, e, &timeout);

    /* No key: the first, after the timeout - one wait of 2 s in ticks. */
    static const int none[] = { BOOTMENU_NO_KEY };
    Script s = { none, 1 };
    CHECK(BootMenuChoose(e, n, 2, script_key, script_say, &s) == 0, "with no key the first entry not chosen");
    CHECK(s.wait_count == 1 && s.waits[0] == 36, "the timeout not waited as 2 s of the BIOS's ticks (36)");
    CHECK(contains(s.said, "  1. TheTaaJ\n") && contains(s.said, "  2. Recovery (recovery)\n"), "the entries not listed as the UEFI loader lists them");
    CHECK(contains(s.said, "Choose 1-4, Enter for 1, e to edit one; 1 boots in 2 s\n"), "the prompt not said as the UEFI loader says it");

    /* A number: that entry. Enter: the first. */
    static const int two[] = { '2' };
    s = (Script){ two, 1 };
    CHECK(BootMenuChoose(e, n, 2, script_key, script_say, &s) == 1, "2 typed: the second entry not chosen");
    static const int enter[] = { '\r' };
    s = (Script){ enter, 1 };
    CHECK(BootMenuChoose(e, n, 2, script_key, script_say, &s) == 0, "Enter: the first entry not chosen");

    /* A number past the entries, then another key: the countdown stops
     * - every wait after is for ever - and a later number chooses. */
    static const int stop[] = { '9', 'x', '3' };
    s = (Script){ stop, 3 };
    CHECK(BootMenuChoose(e, n, 2, script_key, script_say, &s) == 2, "after other keys, 3 did not choose the third");
    CHECK(s.wait_count == 3 && s.waits[0] == 36 && s.waits[1] == BOOTMENU_FOREVER && s.waits[2] == BOOTMENU_FOREVER, "a key that was no choice did not stop the countdown");

    /* A timeout of 0: only a look; then the first. */
    s = (Script){ none, 1 };
    CHECK(BootMenuChoose(e, n, 0, script_key, script_say, &s) == 0 && s.waits[0] == 0, "a timeout of 0 not a look and the first");

    /* e, 2, " debug", a mistake taken back, Enter: the second entry,
     * its line edited - as uefi-menu-test.sh's fourth boot types. */
    static const int edit[] = { 'e', '7', '2', ' ', 'd', 'e', 'b', 'u', 'g', 'z', 8, '\r' };
    s = (Script){ edit, sizeof edit / sizeof edit[0] };
    CHECK(BootMenuChoose(e, n, 2, script_key, script_say, &s) == 1, "e 2: the second entry not chosen");
    CHECK(same(e[1].CommandLine, "recovery debug"), "the edited line not \"recovery debug\"");
    CHECK(contains(s.said, "Edit which? 1-4\n") && contains(s.said, "  command line: recovery debugz\b \b\n"), "the edit not said as typed, Backspace taken back");

    /* Backspace past the start, and keys that are not text: nothing. */
    BootMenuEntry one = { "One", "\\k", "a" };
    static const int bs[] = { 'e', '1', 8, 8, 8, 0, 0x7F, 'b', '\r' };
    s = (Script){ bs, sizeof bs / sizeof bs[0] };
    CHECK(BootMenuChoose(&one, 1, 2, script_key, script_say, &s) == 0 && same(one.CommandLine, "b"), "Backspace past the start or a key that is no text changed the line wrongly");

    /* A full line takes no more. */
    BootMenuEntry full = { "Full", "\\k", "" };
    for (int i = 0; i < 127; i++) full.CommandLine[i] = 'y';
    full.CommandLine[127] = 0;
    static const int more[] = { 'e', '1', 'z', 'z', '\r' };
    s = (Script){ more, sizeof more / sizeof more[0] };
    BootMenuChoose(&full, 1, 2, script_key, script_say, &s);
    CHECK(length(full.CommandLine) == 127 && full.CommandLine[126] == 'y', "a full command line took more keys");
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
    CHECK(BootMenuParse(cfg, length(cfg), e, &timeout) == 1, "the entry read");
    static const int keys[] = { BOOTMENU_NO_KEY };
    Script s = { keys, 1, 0, {0}, 0, {0}, 0 };
    BootMenuChoose(e, 1, timeout, script_key, script_say, &s);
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
    mask_tests();
}

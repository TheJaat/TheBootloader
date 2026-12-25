/* menu.c - the BIOS loader's boot menu (TheTaaJ K133, k133-bios-1).
 *
 * If the boot volume has \kernel\menu.cfg - the CD's ISO 9660 tree, or
 * an installed disk's EFI partition, the same file the UEFI loader reads
 * there - its entries are listed and chosen as the UEFI loader does
 * (headers/boot/bootmenu.h has the rules and the parsing): which kernel,
 * and the command line it is given. With no menu.cfg, nothing changes:
 * the kernel stage 2 always booted, with no command line of its own.
 *
 * Keys and time come from the BIOS, in real mode (stage2.asm's
 * bios_wait_key: int 16h, the tick count); lines go to the screen and
 * the first serial port, where the boot tests read them.
 *
 * The console's width (k133-k106-1): the BIOS's own count of columns
 * (0040:004A), which print.c also wraps by; menu.cfg's `columns 40` or
 * `columns 80` sets VGA text mode 1 or 3 for the menu, and mode 3 is put
 * back after it, as the rest of stage 2 and a kernel left in text mode
 * expect. */

#include <stdint.h>
#include <print.h>
#include <port_io.h>
#include <vfs.h>
#include <boot/bootmenu.h>

extern vfs_operations_t vfs_ops;
extern int bios_wait_key(uint32_t ticks);
extern void bios_set_text_mode(uint32_t mode);
extern void boot_screen_reset(void);
extern unsigned int boot_screen_columns(void);

/* The largest menu.cfg read: nine entries of a full line each, and room
 * for comments. */
#define MENU_FILE_MAX 4096

static void menu_say(void *context, const char *text)
{
    (void)context;
    boot_print((unsigned char *)text);
    for (; *text; text++) {
        if (*text == '\n') {
            while (!(inb(0x3FD) & 0x20)) {}
            outb(0x3F8, '\r');
        }
        while (!(inb(0x3FD) & 0x20)) {}
        outb(0x3F8, (unsigned char)*text);
    }
}

/* A line on the screen and the serial port, for the rest of stage 2
 * (load_kernel's "cannot open"). */
void boot_say(const char *text)
{
    menu_say(0, text);
}

static int menu_key(void *context, uint32_t ticks)
{
    (void)context;
    int key = bios_wait_key(ticks);
    return key < 0 ? BOOTMENU_NO_KEY : BootMenuBiosKey((uint32_t)key);
}

/* The menu, if the boot volume has one: 1 and the chosen entry's kernel
 * (`path`, as the volume opens it; "" for "default", the loader's own
 * choice) and command line (`line`), or 0 with no menu.cfg or none of
 * its entries readable. `installed`: an installed disk's FAT (names
 * without case), else the CD's ISO 9660 (upper-case names). */
int menu_choose(int installed, char *path, unsigned int path_size, char *line, unsigned int line_size)
{
    static char text[MENU_FILE_MAX];
    static BootMenuEntry entries[BOOTMENU_ENTRIES];
    vfs_node_t *file = vfs_ops.open(installed ? "kernel/menu.cfg" : "KERNEL/MENU.CFG");
    if (!file || file->size == 0) return 0;
    unsigned int size = file->size < sizeof text ? file->size : sizeof text;
    int read = vfs_ops.read(file, text, size, 0);
    if (read <= 0) {
        menu_say(0, "  \\kernel\\menu.cfg cannot be read: no menu\n");
        return 0;
    }
    int timeout = 3, columns = 0;
    int count = BootMenuParse(text, (uint32_t)read, entries, &timeout, &columns);
    if (count == 0) return 0;
    /* `columns`: VGA's 40 (mode 1) or 80 (mode 3); another width is
     * none it has, and the screen is kept. */
    int moded = 0;
    if (columns && columns != (int)boot_screen_columns()) {
        if (columns == 40 || columns == 80) {
            bios_set_text_mode(columns == 40 ? 1 : 3);
            boot_screen_reset();
            moded = 1;
        } else {
            menu_say(0, "  no text mode that many columns wide: the screen's kept\n");
        }
    }
    int chosen = BootMenuChoose(entries, count, timeout, boot_screen_columns(), menu_key, menu_say, 0);
    if (moded) {
        bios_set_text_mode(3);
        boot_screen_reset();
    }
    BootMenuEntry *entry = &entries[chosen];
    path[0] = 0;
    if (!BootMenuIsDefault(entry->Path) && !BootMenuVolumePath(entry->Path, !installed, path, path_size)) {
        menu_say(0, "  the entry's path is too long: booting the default kernel\n");
        path[0] = 0;
    }
    uint32_t n = 0;
    while (entry->CommandLine[n] && n + 1 < line_size) {
        line[n] = entry->CommandLine[n];
        n++;
    }
    line[n] = 0;
    menu_say(0, "  booting ");
    menu_say(0, entry->Name);
    menu_say(0, "\n");
    return 1;
}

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
 * the first serial port, where the boot tests read them. */

#include <stdint.h>
#include <print.h>
#include <port_io.h>
#include <vfs.h>
#include <boot/bootmenu.h>

extern vfs_operations_t vfs_ops;
extern int bios_wait_key(uint32_t ticks);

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
    return key < 0 ? BOOTMENU_NO_KEY : (key & 0xFF);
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
    int timeout = 3;
    int count = BootMenuParse(text, (uint32_t)read, entries, &timeout);
    if (count == 0) return 0;
    int chosen = BootMenuChoose(entries, count, timeout, menu_key, menu_say, 0);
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

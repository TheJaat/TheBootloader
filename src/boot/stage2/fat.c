/*
 * fat.c - an installed disk's kernels, read by BIOS (TheTaaJ K134's and
 * K132's BIOS half).
 *
 * An installed TheTaaJ (`install`, K12) keeps its kernels on the EFI
 * system partition (K134), in FAT, where UEFI firmware reads them. A PC
 * that boots by BIOS starts the disk's stage1 (diskboot.asm), which
 * loads this stage2 from the gap after the GPT and leaves "TAAJDISK" at
 * 0x4F0. Then the kernel is not on a CD in ISO 9660 but here:
 *
 *   1. the GPT's EFI system partition (its type GUID);
 *   2. FAT12, 16 or 32 on it, read-only but for one sector (below), with
 *      long names (boot.state is not an 8.3 name);
 *   3. \kernel\boot.state, the A/B state (abstate.h), and what to do
 *      with it - as the UEFI loader does (uefi/ab.h, main.c): a try
 *      taken off before it boots, a try never marked good forgotten,
 *      "slot=a" or "slot=b" on the kernel's command line;
 *   4. \kernel\kernel.elf (A) or \kernel\kernel-b.elf (B).
 *
 * The one write: boot.state, 32 bytes at the start of its first
 * cluster, rewritten in place (read the sector, change it, write it:
 * int 13h function 43h). The file's size never changes, so nothing of
 * FAT's own is written - as the UEFI loader relies on too.
 *
 * Sectors are the disk's, 512 bytes; a disk with others is refused.
 */

#include <stdint.h>
#include <print.h>
#include <mem.h>
#include <boot/bootmenu.h>
#include <vfs.h>
#include <boot/abstate.h>

/* stage2.asm: `count` sectors from `lba` into BIOS_BUFFER, or from it
 * to the disk; 0, or the BIOS's error code. */
extern unsigned int bios_read(unsigned int lba, unsigned int count);
extern unsigned int bios_write(unsigned int lba, unsigned int count);
int memcmp(const void *s1, const void *s2, int n);   /* ISO9660FS.c */
void outb(unsigned short port, unsigned char data);  /* port_io.c */
unsigned char inb(unsigned short port);

#define BIOS_BUFFER ((unsigned char *)0x60000)
#define SECTOR 512
/* Sectors per BIOS call: 32 KiB, as bios_disk.c's (K131). */
#define READ_MAX 64

/* The kernel's command line (longmode.c gives it to the kernel): the
 * boot menu's entry's (K133), then "slot=a" or "slot=b" on an installed
 * disk whose default kernel boots - put together by load_kernel (vfs.c,
 * BootMenuCommandLine); empty with neither. */
char g_commandLine[BOOTMENU_LINE];

/* A line on the screen and on the first serial port: the boot tests
 * read the serial port, as for the UEFI loader's lines. */
static void say(const char *text)
{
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

static uint32_t u16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t u32(const uint8_t *p) { return u16(p) | u16(p + 2) << 16; }

static int disk_read(uint32_t lba, uint32_t count, void *to)
{
    uint8_t *out = to;
    while (count > 0) {
        uint32_t n = count < READ_MAX ? count : READ_MAX;
        int read = 0;
        for (int attempt = 0; attempt < 2 && !read; attempt++) read = bios_read(lba, n) == 0;
        if (!read) {
            say("[FAT] the BIOS could not read the disk\n");
            return -1;
        }
        memcpy(out, BIOS_BUFFER, (int)(n * SECTOR));
        out += n * SECTOR;
        lba += n;
        count -= n;
    }
    return 0;
}

static struct {
    uint32_t fat;           /* the first FAT's sector */
    uint32_t root;          /* FAT12/16: the root directory's sector... */
    uint32_t root_sectors;  /* ...and how many */
    uint32_t root_cluster;  /* FAT32: the root directory's cluster */
    uint32_t data;          /* cluster 2's sector */
    uint32_t per_cluster;   /* sectors per cluster */
    uint32_t clusters;      /* how many */
    int bits;               /* 12, 16 or 32 */
} fs;

static uint8_t scratch[SECTOR];

/* The EFI system partition's type, as a GPT entry holds it:
 * C12A7328-F81F-11D2-BA4B-00A0C93EC93B. */
static const uint8_t ESP_TYPE[16] = {
    0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11, 0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B,
};

/* The EFI system partition's first sector, or 0. */
static uint32_t find_esp(void)
{
    if (disk_read(1, 1, scratch)) return 0;
    if (memcmp(scratch, "EFI PART", 8)) {
        say("[FAT] no GPT on this disk\n");
        return 0;
    }
    uint32_t table = u32(scratch + 72), count = u32(scratch + 80), size = u32(scratch + 84);
    if (size < 128 || size > SECTOR || SECTOR % size) return 0;
    uint32_t per = SECTOR / size;
    for (uint32_t n = 0; n < count && n < 128; n++) {
        if (n % per == 0 && disk_read(table + n / per, 1, scratch)) return 0;
        const uint8_t *entry = scratch + (n % per) * size;
        if (!memcmp(entry, ESP_TYPE, 16)) return u32(entry + 32);
    }
    say("[FAT] no EFI system partition on this disk\n");
    return 0;
}

int fat_mount(void)
{
    uint32_t start = find_esp();
    if (!start || disk_read(start, 1, scratch)) return -1;
    const uint8_t *b = scratch;
    uint32_t per_cluster = b[13], reserved = u16(b + 14), fats = b[16], root_entries = u16(b + 17);
    uint32_t total = u16(b + 19) ? u16(b + 19) : u32(b + 32);
    uint32_t fat_size = u16(b + 22) ? u16(b + 22) : u32(b + 36);
    if (u16(b + 11) != SECTOR || per_cluster == 0 || (per_cluster & (per_cluster - 1)) || fats == 0
        || b[510] != 0x55 || b[511] != 0xAA) {
        say("[FAT] the EFI system partition is not FAT with 512-byte sectors\n");
        return -1;
    }
    fs.per_cluster = per_cluster;
    fs.fat = start + reserved;
    fs.root = fs.fat + fats * fat_size;
    fs.root_sectors = (root_entries * 32 + SECTOR - 1) / SECTOR;
    fs.data = fs.root + fs.root_sectors;
    fs.clusters = (total - (fs.data - start)) / per_cluster;
    /* The kind is the number of clusters (Microsoft's FAT paper). */
    fs.bits = fs.clusters < 4085 ? 12 : fs.clusters < 65525 ? 16 : 32;
    fs.root_cluster = fs.bits == 32 ? u32(b + 44) : 0;
    say("[FAT] the EFI system partition read\n");
    return 0;
}

/* The cluster after `cluster`, or 0 at the end of the chain (or on a
 * bad entry, or a failed read). The FAT's sectors are kept two at a
 * time: a FAT12 entry may straddle two. */
static uint8_t fat_cache[2 * SECTOR];
static uint32_t fat_cached = 0xFFFFFFFF;

static uint32_t next_cluster(uint32_t cluster)
{
    uint32_t offset = fs.bits == 12 ? cluster + cluster / 2 : cluster * (uint32_t)(fs.bits / 8);
    uint32_t lba = fs.fat + offset / SECTOR, at = offset % SECTOR;
    if (lba != fat_cached) {
        if (disk_read(lba, 2, fat_cache)) {
            fat_cached = 0xFFFFFFFF;
            return 0;
        }
        fat_cached = lba;
    }
    uint32_t next;
    if (fs.bits == 12) {
        next = u16(fat_cache + at);
        next = cluster & 1 ? next >> 4 : next & 0xFFF;
    } else if (fs.bits == 16) {
        next = u16(fat_cache + at);
    } else {
        next = u32(fat_cache + at) & 0x0FFFFFFF;
    }
    return next >= 2 && next < fs.clusters + 2 ? next : 0;
}

static uint32_t cluster_sector(uint32_t cluster)
{
    return fs.data + (cluster - 2) * fs.per_cluster;
}

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/* `name` (`length` characters) and `text` (to its 0) alike, case aside:
 * FAT's names are not case-sensitive. */
static int same(const char *name, int length, const char *text)
{
    int n = 0;
    for (; n < length && text[n]; n++)
        if (lower(name[n]) != lower(text[n])) return 0;
    return n == length && text[n] == 0;
}

typedef struct {
    uint32_t cluster;
    uint32_t size;
    int directory;
} Found;

/* Looks for `name` in the directory at `cluster` (0: FAT12/16's root).
 * 1 if found. Long names are put together from their entries, which
 * come before the short one, last part first; a character outside
 * ASCII never matches. */
static int find(uint32_t cluster, const char *name, int length, Found *found)
{
    char long_name[256];
    int have_long = 0;
    uint32_t sector = cluster ? cluster_sector(cluster) : fs.root;
    uint32_t left = cluster ? fs.per_cluster : fs.root_sectors;
    for (;;) {
        if (left == 0) {
            if (!cluster || !(cluster = next_cluster(cluster))) return 0;
            sector = cluster_sector(cluster);
            left = fs.per_cluster;
        }
        if (disk_read(sector, 1, scratch)) return 0;
        for (int at = 0; at < SECTOR; at += 32) {
            const uint8_t *e = scratch + at;
            if (e[0] == 0) return 0;
            if (e[0] == 0xE5) {
                have_long = 0;
                continue;
            }
            if (e[11] == 0x0F) {
                static const uint8_t places[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
                int part = (e[0] & 0x1F) - 1;
                if (part < 0 || part > 18) {
                    have_long = 0;
                    continue;
                }
                if (e[0] & 0x40) {
                    have_long = 1;
                    long_name[(part + 1) * 13] = 0;
                }
                for (int k = 0; k < 13; k++) {
                    uint32_t c = u16(e + places[k]);
                    long_name[part * 13 + k] = c == 0 ? 0 : c == 0xFFFF ? 0 : c < 0x80 ? (char)c : (char)0xFF;
                }
                continue;
            }
            if (e[11] & 0x08) { /* the volume's label */
                have_long = 0;
                continue;
            }
            /* The short name, as "NAME.EXT". */
            char short_name[13];
            int n = 0;
            for (int k = 0; k < 8 && e[k] != ' '; k++) short_name[n++] = (char)e[k];
            if (e[8] != ' ') {
                short_name[n++] = '.';
                for (int k = 8; k < 11 && e[k] != ' '; k++) short_name[n++] = (char)e[k];
            }
            short_name[n] = 0;
            int match = (have_long && same(name, length, long_name)) || same(name, length, short_name);
            have_long = 0;
            if (match) {
                found->cluster = u16(e + 20) << 16 | u16(e + 26);
                found->size = u32(e + 28);
                found->directory = (e[11] & 0x10) != 0;
                return 1;
            }
        }
        sector++;
        left--;
    }
}

/* Two files may be open at once: the kernel and boot.state. */
static vfs_node_t nodes[2];
static int next_node;

/* `path`, its parts parted by / or \, from the root. */
vfs_node_t *fat_open(const char *path)
{
    Found here = { fs.root_cluster, 0, 1 };
    while (*path) {
        while (*path == '/' || *path == '\\') path++;
        int length = 0;
        while (path[length] && path[length] != '/' && path[length] != '\\') length++;
        if (length == 0) break;
        if (!here.directory || !find(here.cluster, path, length, &here)) return 0;
        path += length;
    }
    if (here.directory) return 0;
    vfs_node_t *node = &nodes[next_node++ % 2];
    node->size = here.size;
    node->sector = here.cluster;  /* its first cluster */
    node->is_directory = 0;
    node->next = 0;
    return node;
}

/* `size` bytes of the file from `offset`, to `buffer`. The number read,
 * or -1. Runs of clusters one after another on the disk are read in one
 * go: the kernel's 4 MiB would otherwise be a BIOS call per cluster. */
int fat_read(vfs_node_t *node, void *buffer, unsigned int size, unsigned int offset)
{
    if (offset >= node->size) return 0;
    if (size > node->size - offset) size = node->size - offset;
    uint32_t cluster_bytes = fs.per_cluster * SECTOR;
    uint32_t cluster = node->sector;
    for (uint32_t skip = offset / cluster_bytes; skip > 0; skip--)
        if (!(cluster = next_cluster(cluster))) return -1;
    uint32_t within = offset % cluster_bytes;
    uint8_t *out = buffer;
    uint32_t done = 0;
    while (done < size) {
        if (cluster < 2) return -1;
        uint32_t want = size - done;
        uint32_t run = 1;
        while (run * cluster_bytes - within < want && next_cluster(cluster + run - 1) == cluster + run) run++;
        uint32_t room = run * cluster_bytes - within;
        if (want > room) want = room;
        uint32_t lba = cluster_sector(cluster) + within / SECTOR, part = within % SECTOR, n;
        if (part == 0 && want >= SECTOR) {
            n = want / SECTOR * SECTOR;
            if (disk_read(lba, n / SECTOR, out)) return -1;
        } else {
            n = SECTOR - part < want ? SECTOR - part : want;
            if (disk_read(lba, 1, scratch)) return -1;
            memcpy(out, scratch + part, (int)n);
        }
        out += n;
        done += n;
        within += n;
        while (within >= cluster_bytes && done < size) {
            within -= cluster_bytes;
            cluster = next_cluster(cluster);
        }
    }
    return (int)size;
}

void fat_list(const char *path)
{
    (void)path;
}

/* Writes `size` bytes (at most a sector) over the start of `node`'s
 * first cluster: boot.state. 0, or -1. */
static int fat_write_start(vfs_node_t *node, const void *data, unsigned int size)
{
    uint32_t lba = cluster_sector(node->sector);
    if (node->sector < 2 || size > SECTOR || disk_read(lba, 1, scratch)) return -1;
    memcpy(scratch, data, (int)size);
    memcpy(BIOS_BUFFER, scratch, SECTOR);
    return bios_write(lba, 1) == 0 ? 0 : -1;
}

/* Which kernel boots, by \kernel\boot.state (K132): its path, and its
 * slot's letter in `*slot` for the command line's "slot=" (load_kernel
 * puts it after the menu's line, K133). With no boot.state, kernel A and
 * no slot (0), as the UEFI loader does. */
const char *fat_choose_kernel(char *slot_out)
{
    static const char *const A = "kernel/kernel.elf", *const B = "kernel/kernel-b.elf";
    vfs_node_t *file = fat_open("kernel/boot.state");
    char text[AB_STATE_SIZE];
    AbState ab;
    if (!file) return A;
    if (fat_read(file, text, sizeof text, 0) <= 0 || !AbParse(text, file->size < sizeof text ? file->size : sizeof text, &ab)) {
        say("  \\kernel\\boot.state is not one this loader reads: booting \\kernel\\kernel.elf\n");
        return A;
    }
    char slot = ab.Good;
    if (ab.Try != '-' && ab.Left > 0) {
        /* A try taken off before the kernel runs: one that hangs or
         * resets the machine is not tried again and again. If that
         * cannot be written, the try is not made at all. */
        AbState next = ab;
        next.Left--;
        AbFormat(&next, text);
        if (fat_write_start(file, text, sizeof text)) {
            say("  cannot write boot.state: not trying the new kernel\n");
        } else {
            slot = ab.Try;
            char line[] = "  trying kernel ? (it boots this once unless marked good)\n";
            line[16] = (char)(slot - 'a' + 'A');
            say(line);
        }
    } else if (ab.Try != '-') {
        /* Tried, and never marked good: back to the good one. */
        char line[] = "  kernel ? was tried and not marked good: booting kernel ?\n";
        line[9] = (char)(ab.Try - 'a' + 'A');
        line[57] = (char)(ab.Good - 'a' + 'A');
        say(line);
        AbState next = ab;
        next.Try = '-';
        next.Left = 0;
        AbFormat(&next, text);
        if (fat_write_start(file, text, sizeof text)) say("  cannot write boot.state\n");
    }
    *slot_out = slot;
    return slot == 'b' ? B : A;
}

/* 1 if stage2 came from an installed disk's stage1 (diskboot.asm), which
 * leaves "TAAJDISK" at 0x4F0. Wiped once read: a restart from a CD must
 * not find it still there. */
int from_installed_disk(void)
{
    unsigned char *mark = (unsigned char *)0x4F0;
    int yes = !memcmp(mark, "TAAJDISK", 8);
    for (int n = 0; n < 9; n++) mark[n] = 0;
    return yes;
}

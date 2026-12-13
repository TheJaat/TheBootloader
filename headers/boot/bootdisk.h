#ifndef __BOOTDISK_H__
#define __BOOTDISK_H__

/* bootdisk.h - the boot disk's identity, as written on it (TheTaaJ K78,
 * usb-disk-2): what BootInfo's BootDisk fields carry, for the kernel's
 * USB stick driver to find the system's disk by - never by the order
 * the disks are found in.
 *
 * Pure C, no firmware: both loaders use it, and the stage 2 host tests
 * run it (tests/bootdisk_test.c).
 *
 *   BIOS  stage 2 reads the boot disk's first two sectors and gives them
 *         to BootDiskFromSectors: a GPT disk (a protective MBR, type
 *         0xEE, and the "EFI PART" header in sector 1) by its disk GUID;
 *         an MBR disk by its signature.
 *   UEFI  the loader's own device path ends in the firmware's "hard
 *         drive" node for the partition it came from, which carries the
 *         same signature or GUID: BootDiskFromHardDriveNode. A hybrid
 *         image's stick may be found as a CD instead (a CD-ROM node, its
 *         El Torito image); then the whole disk is asked, as by the
 *         BIOS loader: BootDiskOfImage in common.h.
 *
 * An identity of zeroes is none: an image made without one (mkiso
 * writes a random non-zero signature in each since usb-disk-2) is not
 * told apart by it. */

#include <stdint.h>

#ifndef TAAJ_BOOT_DISK_NONE
#define TAAJ_BOOT_DISK_NONE     0
#define TAAJ_BOOT_DISK_MBR      1
#define TAAJ_BOOT_DISK_GPT      2
#endif

/* The MBR's disk signature: bytes 440-443 of sector 0. */
#define BOOT_DISK_MBR_SIGNATURE 440
/* GPT header (sector 1): "EFI PART", and the disk GUID at byte 56. */
#define BOOT_DISK_GPT_GUID      56

static inline int BootDiskAllZero(const uint8_t *Bytes, uint32_t Length)
{
    for (uint32_t i = 0; i < Length; i++)
        if (Bytes[i]) return 0;
    return 1;
}

static inline void BootDiskCopy(uint8_t Id[16], const uint8_t *From, uint32_t Length)
{
    for (uint32_t i = 0; i < 16; i++)
        Id[i] = i < Length ? From[i] : 0;
}

/* The identity in a disk's first two 512-byte sectors (`Sector1` may be
 * 0: not read). Its kind (TAAJ_BOOT_DISK_*), with `Id` and `*Length`
 * filled; NONE if the disk has none - no 55 AA, or zeroes. */
static inline uint32_t BootDiskFromSectors(const uint8_t *Sector0, const uint8_t *Sector1, uint8_t Id[16], uint32_t *Length)
{
    BootDiskCopy(Id, 0, 0);
    *Length = 0;
    if (Sector0[510] != 0x55 || Sector0[511] != 0xAA) return TAAJ_BOOT_DISK_NONE;
    /* A protective MBR: one of its four entries (at 446, 16 bytes
     * each, the type at 4) is 0xEE. Then the GPT header says. */
    int Protective = 0;
    for (int Entry = 0; Entry < 4; Entry++)
        if (Sector0[446 + 16 * Entry + 4] == 0xEE) Protective = 1;
    if (Protective) {
        static const char Magic[8] = { 'E', 'F', 'I', ' ', 'P', 'A', 'R', 'T' };
        if (!Sector1) return TAAJ_BOOT_DISK_NONE;
        for (int i = 0; i < 8; i++)
            if (Sector1[i] != (uint8_t)Magic[i]) return TAAJ_BOOT_DISK_NONE;
        if (BootDiskAllZero(Sector1 + BOOT_DISK_GPT_GUID, 16)) return TAAJ_BOOT_DISK_NONE;
        BootDiskCopy(Id, Sector1 + BOOT_DISK_GPT_GUID, 16);
        *Length = 16;
        return TAAJ_BOOT_DISK_GPT;
    }
    if (BootDiskAllZero(Sector0 + BOOT_DISK_MBR_SIGNATURE, 4)) return TAAJ_BOOT_DISK_NONE;
    BootDiskCopy(Id, Sector0 + BOOT_DISK_MBR_SIGNATURE, 4);
    *Length = 4;
    return TAAJ_BOOT_DISK_MBR;
}

/* UEFI's "hard drive" media device path node (type 4, subtype 1, 42
 * bytes): the partition number, start and size, then the disk's
 * signature (16 bytes at 24), the partition format (40) and the
 * signature's type (41: 1 MBR, 2 GUID). */
#define BOOT_DISK_NODE_LENGTH   42

/* The identity in one device path node; NONE if it is not a hard drive
 * node, or has no signature. */
static inline uint32_t BootDiskFromHardDriveNode(const uint8_t *Node, uint8_t Id[16], uint32_t *Length)
{
    BootDiskCopy(Id, 0, 0);
    *Length = 0;
    uint32_t NodeLength = Node[2] | (uint32_t)Node[3] << 8;
    if (Node[0] != 4 || Node[1] != 1 || NodeLength < BOOT_DISK_NODE_LENGTH) return TAAJ_BOOT_DISK_NONE;
    const uint8_t *Signature = Node + 24;
    uint32_t Kind = Node[41] == 1 ? TAAJ_BOOT_DISK_MBR : Node[41] == 2 ? TAAJ_BOOT_DISK_GPT : TAAJ_BOOT_DISK_NONE;
    uint32_t Bytes = Kind == TAAJ_BOOT_DISK_MBR ? 4 : 16;
    if (Kind == TAAJ_BOOT_DISK_NONE || BootDiskAllZero(Signature, Bytes)) return TAAJ_BOOT_DISK_NONE;
    BootDiskCopy(Id, Signature, Bytes);
    *Length = Bytes;
    return Kind;
}

/* A media node that is a part of a disk: the "hard drive" node (a
 * partition) or the CD-ROM one (an El Torito image). The first in a path
 * is the part of the disk itself; one after it is a part of that part. */
static inline int BootDiskIsPartNode(const uint8_t *Node)
{
    return Node[0] == 4 && (Node[1] == 1 || Node[1] == 2);
}

/* Walks a whole device path (nodes until the end node, type 0x7F) for
 * the identity in its first hard drive or CD-ROM node (a CD's has none).
 * Not a later one's: EDK2 takes a hybrid stick for a CD, and the boot
 * image in it - a FAT, whose first sector looks like an MBR - for a disk
 * of its own, so that path is .../CD-ROM/HD, the HD node's signature
 * whatever that sector holds (stick64-test, TheTaaJ's night-b19). At
 * most `Limit` bytes are looked at, so a broken path cannot run on. */
static inline uint32_t BootDiskFromDevicePath(const uint8_t *Path, uint32_t Limit, uint8_t Id[16], uint32_t *Length)
{
    uint32_t At = 0;
    BootDiskCopy(Id, 0, 0);
    *Length = 0;
    while (Path && At + 4 <= Limit && Path[At] != 0x7F) {
        uint32_t NodeLength = Path[At + 2] | (uint32_t)Path[At + 3] << 8;
        if (NodeLength < 4 || At + NodeLength > Limit) break;
        if (BootDiskIsPartNode(Path + At)) return BootDiskFromHardDriveNode(Path + At, Id, Length);
        At += NodeLength;
    }
    return TAAJ_BOOT_DISK_NONE;
}

/* The TaajFS volume id (TheTaaJ K78, usb-volid-1; TaajFS version 20,
 * volid-1): 16 bytes in the volume's own superblock, so the system's
 * volume is known wherever it is copied or moved - not only by the disk
 * it was on. Two superblock slots: block 0 and block 1 of the volume
 * (TaajFS blocks are 4096 bytes: slot 1 is 8 sectors on). Each slot's
 * first sector:
 *
 *     0  magic "JAFS" (0x5346414A, little-endian)
 *     4  version, u32 LE: 20 or more
 *     8  block size, u32 LE: 4096
 *    16  generation, u32 LE: the live slot has the higher
 *    28  features, u32 LE: bit 4 (0x10), "a volume id"
 *    72  the id, 16 bytes (all zeroes: none)
 *    88  CRC-32 (zlib's, IEEE) of bytes 0-87
 *
 * A slot whose CRC does not hold is not trusted (the CRC covers the
 * magic, generation and features too): the other slot is used. Of two
 * that hold, the higher generation's. Read only - the loader never
 * writes the volume. */
#define TAAJFS_MAGIC            0x5346414Au
#define TAAJFS_VOLUME_ID_VERSION 20u
#define TAAJFS_BLOCK_SIZE       4096u
#define TAAJFS_FEATURE_VOLUME_ID 0x10u
#define TAAJFS_VOLUME_ID_AT     72
#define TAAJFS_VOLUME_ID_CHECK  88
/* Slot 1's first sector, counted from the volume's first. */
#define TAAJFS_SLOT1_SECTOR     (TAAJFS_BLOCK_SIZE / 512)

static inline uint32_t BootDiskLe32(const uint8_t *At)
{
    return At[0] | (uint32_t)At[1] << 8 | (uint32_t)At[2] << 16 | (uint32_t)At[3] << 24;
}

/* zlib's CRC-32 (IEEE, reflected, 0xEDB88320), a bit at a time: 88
 * bytes, twice, once a boot. */
static inline uint32_t BootDiskCrc32(const uint8_t *Bytes, uint32_t Length)
{
    uint32_t Crc = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < Length; i++) {
        Crc ^= Bytes[i];
        for (int Bit = 0; Bit < 8; Bit++)
            Crc = (Crc & 1) ? (Crc >> 1) ^ 0xEDB88320u : Crc >> 1;
    }
    return ~Crc;
}

/* One slot's id, if it has one that holds: 1 with `Id` and
 * `*Generation` filled; 0 if not (not TaajFS, older than version 20,
 * no feature bit, zeroes, or the CRC does not hold). */
static inline int BootDiskSlotVolumeId(const uint8_t *Sector, uint8_t Id[16], uint32_t *Generation)
{
    if (!Sector) return 0;
    if (BootDiskLe32(Sector) != TAAJFS_MAGIC) return 0;
    if (BootDiskLe32(Sector + 4) < TAAJFS_VOLUME_ID_VERSION) return 0;
    if (BootDiskLe32(Sector + 8) != TAAJFS_BLOCK_SIZE) return 0;
    if (!(BootDiskLe32(Sector + 28) & TAAJFS_FEATURE_VOLUME_ID)) return 0;
    if (BootDiskCrc32(Sector, TAAJFS_VOLUME_ID_CHECK) != BootDiskLe32(Sector + TAAJFS_VOLUME_ID_CHECK)) return 0;
    if (BootDiskAllZero(Sector + TAAJFS_VOLUME_ID_AT, 16)) return 0;
    BootDiskCopy(Id, Sector + TAAJFS_VOLUME_ID_AT, 16);
    *Generation = BootDiskLe32(Sector + 16);
    return 1;
}

/* The volume's id from its two slots' first sectors (either may be 0:
 * not read): 1 with `Id` filled, 0 with `Id` zeroed if neither slot
 * has one that holds. */
static inline int BootDiskVolumeId(const uint8_t *Slot0, const uint8_t *Slot1, uint8_t Id[16])
{
    uint8_t Id0[16], Id1[16];
    uint32_t Gen0 = 0, Gen1 = 0;
    int Has0 = BootDiskSlotVolumeId(Slot0, Id0, &Gen0);
    int Has1 = BootDiskSlotVolumeId(Slot1, Id1, &Gen1);
    BootDiskCopy(Id, 0, 0);
    if (Has0 && (!Has1 || Gen0 >= Gen1)) BootDiskCopy(Id, Id0, 16);
    else if (Has1) BootDiskCopy(Id, Id1, 16);
    else return 0;
    return 1;
}

/* The whole disk's device path, from the loader's own (UEFI, usb-volid-1):
 * the nodes before the first hard-drive or CD-ROM node (the partition,
 * or the boot image a hybrid stick was found to have as a CD), then an
 * end node - what LocateDevicePath takes to find the disk's own Block
 * I/O, which reaches every partition, TaajFS's too. Into `Out` (at most
 * `OutMax` bytes); its length, or 0: neither node (the loader came
 * from a whole disk), or no room. At most `Limit` bytes of
 * `Path` are looked at. */
static inline uint32_t BootDiskWholeDiskPath(const uint8_t *Path, uint32_t Limit, uint8_t *Out, uint32_t OutMax)
{
    uint32_t At = 0;
    while (Path && At + 4 <= Limit && Path[At] != 0x7F) {
        uint32_t NodeLength = Path[At + 2] | (uint32_t)Path[At + 3] << 8;
        if (NodeLength < 4 || At + NodeLength > Limit) return 0;
        if (BootDiskIsPartNode(Path + At)) {
            if (At == 0 || At + 4 > OutMax) return 0;
            for (uint32_t i = 0; i < At; i++) Out[i] = Path[i];
            Out[At] = 0x7F; Out[At + 1] = 0xFF; Out[At + 2] = 4; Out[At + 3] = 0;
            return At + 4;
        }
        At += NodeLength;
    }
    return 0;
}

/* Where on the boot disk its TaajFS volume starts (usb-volid-1), as
 * taajfs's partition.rs finds it:
 *   - a disk that is one volume from sector 0 (the run disk, test
 *     disks): TaajFS's magic in sector 0;
 *   - an MBR (a stick: the hybrid image's table) with an entry of type
 *     0x7F;
 *   - a GPT (an installed disk) with an entry of TaajFS's type GUID,
 *     63269D6B-DB35-4854-9CD8-787AF848B87B.
 * `Read` reads one 512-byte sector (0, or not 0: it could not); the
 * GPT's entries are read through it, at most GPT_ENTRY_SECTORS_MAX
 * sectors of them. The table's CRCs are not checked here: a wrong
 * start only finds sectors whose superblock CRC does not hold, which
 * gives no id. 1 with `*First` set, or 0. */
typedef int (*BootDiskReadSector)(void *Context, uint64_t Sector, uint8_t *Buffer);

#define TAAJFS_MBR_TYPE         0x7F
#define BOOT_DISK_GPT_ENTRIES_MAX 128
static const uint8_t TaajfsGptType[16] = {
    0x6b, 0x9d, 0x26, 0x63, 0x35, 0xdb, 0x54, 0x48, 0x9c, 0xd8, 0x78, 0x7a, 0xf8, 0x48, 0xb8, 0x7b,
};

static inline uint64_t BootDiskLe64(const uint8_t *At)
{
    return BootDiskLe32(At) | (uint64_t)BootDiskLe32(At + 4) << 32;
}

static inline int BootDiskFindVolume(const uint8_t *Sector0, const uint8_t *Sector1, BootDiskReadSector Read, void *Context, uint64_t *First)
{
    *First = 0;
    if (BootDiskLe32(Sector0) == TAAJFS_MAGIC) return 1;
    if (Sector0[510] != 0x55 || Sector0[511] != 0xAA) return 0;
    int Protective = 0;
    for (int Entry = 0; Entry < 4; Entry++) {
        const uint8_t *E = Sector0 + 446 + 16 * Entry;
        if (E[4] == 0xEE) Protective = 1;
    }
    if (!Protective) {
        for (int Entry = 0; Entry < 4; Entry++) {
            const uint8_t *E = Sector0 + 446 + 16 * Entry;
            uint32_t Start = BootDiskLe32(E + 8), Count = BootDiskLe32(E + 12);
            if (E[4] == TAAJFS_MBR_TYPE && Start > 0 && Count > TAAJFS_SLOT1_SECTOR) {
                *First = Start;
                return 1;
            }
        }
        return 0;
    }
    static const char Magic[8] = { 'E', 'F', 'I', ' ', 'P', 'A', 'R', 'T' };
    if (!Sector1) return 0;
    for (int i = 0; i < 8; i++)
        if (Sector1[i] != (uint8_t)Magic[i]) return 0;
    uint64_t Entries = BootDiskLe64(Sector1 + 72);
    uint32_t Count = BootDiskLe32(Sector1 + 80), Size = BootDiskLe32(Sector1 + 84);
    if (Entries < 2 || (Size != 128 && Size != 256 && Size != 512)) return 0;
    if (Count > BOOT_DISK_GPT_ENTRIES_MAX) Count = BOOT_DISK_GPT_ENTRIES_MAX;
    /* Static, not on stage 2's small stack. */
    static uint8_t Sector[512];
    uint32_t PerSector = 512 / Size;
    for (uint32_t n = 0; n < Count; n++) {
        if (n % PerSector == 0 && Read(Context, Entries + n / PerSector, Sector) != 0) return 0;
        const uint8_t *E = Sector + (n % PerSector) * Size;
        int Same = 1;
        for (int i = 0; i < 16; i++)
            if (E[i] != TaajfsGptType[i]) Same = 0;
        uint64_t Start = BootDiskLe64(E + 32), Last = BootDiskLe64(E + 40);
        if (Same && Start > 0 && Last > Start + TAAJFS_SLOT1_SECTOR) {
            *First = Start;
            return 1;
        }
    }
    return 0;
}

/* The boot disk's TaajFS volume id: its volume found, its two slots'
 * first sectors read. 1 with `Id` filled, or 0 (`Id` zeroed). */
static inline int BootDiskVolumeIdOfDisk(const uint8_t *Sector0, const uint8_t *Sector1, BootDiskReadSector Read, void *Context, uint8_t Id[16])
{
    static uint8_t Slot0[512], Slot1[512];
    uint64_t First;
    BootDiskCopy(Id, 0, 0);
    if (!BootDiskFindVolume(Sector0, Sector1, Read, Context, &First)) return 0;
    int Has0 = Read(Context, First, Slot0) == 0;
    int Has1 = Read(Context, First + TAAJFS_SLOT1_SECTOR, Slot1) == 0;
    return BootDiskVolumeId(Has0 ? Slot0 : 0, Has1 ? Slot1 : 0, Id);
}

#endif /* __BOOTDISK_H__ */

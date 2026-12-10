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
 *         same signature or GUID: BootDiskFromHardDriveNode.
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

/* Walks a whole device path (nodes until the end node, type 0x7F) for
 * its hard drive node's identity. At most `Limit` bytes are looked at,
 * so a broken path cannot run on. */
static inline uint32_t BootDiskFromDevicePath(const uint8_t *Path, uint32_t Limit, uint8_t Id[16], uint32_t *Length)
{
    uint32_t At = 0;
    BootDiskCopy(Id, 0, 0);
    *Length = 0;
    while (Path && At + 4 <= Limit && Path[At] != 0x7F) {
        uint32_t NodeLength = Path[At + 2] | (uint32_t)Path[At + 3] << 8;
        if (NodeLength < 4 || At + NodeLength > Limit) break;
        uint32_t Kind = BootDiskFromHardDriveNode(Path + At, Id, Length);
        if (Kind != TAAJ_BOOT_DISK_NONE) return Kind;
        At += NodeLength;
    }
    return TAAJ_BOOT_DISK_NONE;
}

#endif /* __BOOTDISK_H__ */

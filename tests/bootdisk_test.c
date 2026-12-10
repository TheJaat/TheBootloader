/* bootdisk_test.c - the boot disk's identity (TheTaaJ K78, usb-disk-2):
 * bootdisk.h's readers, and stage 2's read of the disk's first sectors
 * (bios_disk.c's read_disk_start) through the simulated BIOS. */

#include "harness.h"
#include <boot/taajboot.h>
#include <boot/bootdisk.h>

extern int read_disk_start(unsigned char *buffer);

static uint8_t Image[4 * SECTOR];

static void clear(uint8_t *Bytes, uint32_t Length)
{
    for (uint32_t i = 0; i < Length; i++) Bytes[i] = 0;
}

/* A TaajFS superblock slot's first sector: version, generation,
 * features, the id (bytes 72-87, each `Fill` + its place), and its CRC
 * at 88 - as volid-1's tfstool writes it. */
static void slot(uint8_t *Sector, uint32_t Version, uint32_t Generation, uint32_t Features, uint8_t Fill)
{
    clear(Sector, 512);
    uint32_t Words[8] = { TAAJFS_MAGIC, Version, TAAJFS_BLOCK_SIZE, 1000, Generation, 2, 0, Features };
    for (int w = 0; w < 8; w++)
        for (int b = 0; b < 4; b++) Sector[4 * w + b] = (uint8_t)(Words[w] >> (8 * b));
    for (int i = 0; i < 16; i++) Sector[TAAJFS_VOLUME_ID_AT + i] = Fill ? (uint8_t)(Fill + i) : 0;
    uint32_t Crc = BootDiskCrc32(Sector, TAAJFS_VOLUME_ID_CHECK);
    for (int b = 0; b < 4; b++) Sector[TAAJFS_VOLUME_ID_CHECK + b] = (uint8_t)(Crc >> (8 * b));
}

static void volume_id_tests(void)
{
    static uint8_t A[512], B[512];
    uint8_t Id[16];
    /* zlib's CRC-32: the standard check value. */
    CHECK(BootDiskCrc32((const uint8_t *)"123456789", 9) == 0xCBF43926u, "the CRC is not zlib's");

    /* Both slots alike: the id. */
    slot(A, 20, 7, 0x10, 0x40);
    slot(B, 20, 6, 0x10, 0x40);
    CHECK(BootDiskVolumeId(A, B, Id) == 1 && Id[0] == 0x40 && Id[15] == 0x4F, "a volume id in both slots not read");
    /* The higher generation's, whichever slot it is in. */
    slot(B, 20, 8, 0x10, 0x80);
    CHECK(BootDiskVolumeId(A, B, Id) == 1 && Id[0] == 0x80, "slot 1's higher generation not taken");
    slot(A, 20, 9, 0x10, 0x20);
    CHECK(BootDiskVolumeId(A, B, Id) == 1 && Id[0] == 0x20, "slot 0's higher generation not taken");
    /* A bad CRC: that slot is not trusted, the other one is - even
     * with the lower generation. A byte of the id changed, then the
     * generation (the CRC covers it). */
    A[TAAJFS_VOLUME_ID_AT + 3] ^= 1;
    CHECK(BootDiskVolumeId(A, B, Id) == 1 && Id[0] == 0x80, "an id whose CRC fails trusted");
    slot(A, 20, 9, 0x10, 0x20);
    A[16] ^= 0x40;
    CHECK(BootDiskVolumeId(A, B, Id) == 1 && Id[0] == 0x80, "a generation the CRC does not cover trusted");
    B[TAAJFS_VOLUME_ID_CHECK] ^= 1;
    CHECK(BootDiskVolumeId(A, B, Id) == 0 && BootDiskAllZero(Id, 16), "neither slot holds, but an id given");
    /* No feature bit, an older version, another block size, not
     * TaajFS, zeroes: no id (the CRC itself holding). */
    slot(A, 20, 1, 0x00, 0x40);
    CHECK(BootDiskVolumeId(A, 0, Id) == 0, "an id without the feature bit");
    slot(A, 19, 1, 0x10, 0x40);
    CHECK(BootDiskVolumeId(A, 0, Id) == 0, "an id at version 19");
    slot(A, 20, 1, 0x10, 0);
    CHECK(BootDiskVolumeId(A, 0, Id) == 0, "all zeroes taken for an id");
    slot(A, 20, 1, 0x10, 0x40);
    A[8] = 0; A[9] = 0x20;  /* 8192: not TaajFS's block */
    CHECK(BootDiskVolumeId(A, 0, Id) == 0, "another block size's slot trusted");
    slot(A, 20, 1, 0x10, 0x40);
    A[0] ^= 0xFF;
    CHECK(BootDiskVolumeId(A, 0, Id) == 0, "a slot that is not TaajFS");
    /* One slot unread (0), the other good. */
    slot(B, 21, 3, 0x10 | 0x8, 0x55);
    CHECK(BootDiskVolumeId(0, B, Id) == 1 && Id[0] == 0x55, "slot 1 alone not read; later versions and other features kept");
    CHECK(BootDiskVolumeId(0, 0, Id) == 0, "nothing read, an id given");

    /* A slot made by Python's zlib (as usb's test has it), not by this
     * file's CRC: the same CRC as volid-1's tfstool. */
    static const uint8_t Zlib[92] = {
        0x4a,0x41,0x46,0x53, 0x14,0,0,0, 0,0x10,0,0, 0,0x08,0,0, 5,0,0,0, 2,0,0,0, 0,0,0,0, 0x10,0,0,0,
        [72] = 0xa0,0xa1,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,0xa8,0xa9,0xaa,0xab,0xac,0xad,0xae,0xaf, 0x8b,0x29,0x19,0x72 };
    clear(A, 512);
    for (int i = 0; i < 92; i++) A[i] = Zlib[i];
    CHECK(BootDiskVolumeId(A, 0, Id) == 1 && Id[0] == 0xA0 && Id[15] == 0xAF, "a slot zlib checked not read");
}

void bootdisk_tests(void)
{
    uint8_t Id[16];
    uint32_t Length;

    /* An MBR disk: 55 AA, a signature, no 0xEE entry. */
    clear(Image, sizeof Image);
    Image[510] = 0x55; Image[511] = 0xAA;
    Image[446 + 4] = 0x17;             /* the hybrid's ISO partition */
    Image[440] = 0x78; Image[441] = 0x56; Image[442] = 0x34; Image[443] = 0x12;
    CHECK(BootDiskFromSectors(Image, Image + 512, Id, &Length) == TAAJ_BOOT_DISK_MBR, "an MBR disk's signature not read");
    CHECK(Length == 4 && Id[0] == 0x78 && Id[3] == 0x12 && Id[4] == 0 && Id[15] == 0, "the signature's bytes, as on the disk, the rest zero");

    /* No signature (zeroes), or no 55 AA: none. */
    Image[440] = Image[441] = Image[442] = Image[443] = 0;
    CHECK(BootDiskFromSectors(Image, Image + 512, Id, &Length) == TAAJ_BOOT_DISK_NONE && Length == 0, "a zero signature taken");
    Image[440] = 1;
    Image[511] = 0;
    CHECK(BootDiskFromSectors(Image, Image + 512, Id, &Length) == TAAJ_BOOT_DISK_NONE, "a sector without 55 AA taken");
    Image[511] = 0xAA;

    /* A GPT disk: a protective MBR, and the header's disk GUID. */
    Image[446 + 16 + 4] = 0xEE;
    CHECK(BootDiskFromSectors(Image, Image + 512, Id, &Length) == TAAJ_BOOT_DISK_NONE, "a protective MBR without a GPT header taken by its signature");
    CHECK(BootDiskFromSectors(Image, 0, Id, &Length) == TAAJ_BOOT_DISK_NONE, "a GPT disk with sector 1 unread");
    const char *Magic = "EFI PART";
    for (int i = 0; i < 8; i++) Image[512 + i] = (uint8_t)Magic[i];
    for (int i = 0; i < 16; i++) Image[512 + 56 + i] = (uint8_t)(0xA0 + i);
    CHECK(BootDiskFromSectors(Image, Image + 512, Id, &Length) == TAAJ_BOOT_DISK_GPT, "a GPT disk's GUID not read");
    CHECK(Length == 16 && Id[0] == 0xA0 && Id[15] == 0xAF, "the GUID's 16 bytes");

    /* Stage 2's read: a stick (512-byte sectors) gives its first two
     * sectors; a CD gives none; a disk whose first sector cannot be
     * read gives none - and is never told by its identity. */
    static uint8_t Start[1024];
    disk_use(Image, 4);
    wDiskSectorSize = 512;
    CHECK(read_disk_start(Start) == 0 && Start[510] == 0x55 && Start[512] == 'E', "a stick's first two sectors not read");
    CHECK(!disk_broke_rule, "two sectors in one call the BIOS takes");
    wDiskSectorSize = 2048;
    CHECK(read_disk_start(Start) == -1, "a CD's system area taken for an MBR");
    wDiskSectorSize = 512;
    disk_fail_at = 0;
    CHECK(read_disk_start(Start) == -1, "a disk whose first sector fails gave an identity");
    disk_use(0, 0);
    wDiskSectorSize = 2048;

    /* UEFI: a path to a partition - PCI, USB, then the hard drive node
     * (MBR signature), then the end node. */
    static uint8_t Path[64];
    clear(Path, sizeof Path);
    Path[0] = 1; Path[1] = 1; Path[2] = 6;                  /* PCI, 6 bytes */
    Path[6] = 3; Path[7] = 5; Path[8] = 6;                  /* USB, 6 bytes */
    uint8_t *Node = Path + 12;
    Node[0] = 4; Node[1] = 1; Node[2] = BOOT_DISK_NODE_LENGTH;
    Node[24] = 0x78; Node[25] = 0x56; Node[26] = 0x34; Node[27] = 0x12;
    Node[40] = 1; Node[41] = 1;                             /* MBR, MBR signature */
    Path[12 + BOOT_DISK_NODE_LENGTH] = 0x7F; Path[12 + BOOT_DISK_NODE_LENGTH + 1] = 0xFF; Path[12 + BOOT_DISK_NODE_LENGTH + 2] = 4;
    CHECK(BootDiskFromDevicePath(Path, sizeof Path, Id, &Length) == TAAJ_BOOT_DISK_MBR && Length == 4 && Id[0] == 0x78 && Id[3] == 0x12,
          "the hard drive node's MBR signature not found");
    Node[41] = 2;
    CHECK(BootDiskFromDevicePath(Path, sizeof Path, Id, &Length) == TAAJ_BOOT_DISK_GPT && Length == 16, "a GUID signature");
    Node[41] = 0;
    CHECK(BootDiskFromDevicePath(Path, sizeof Path, Id, &Length) == TAAJ_BOOT_DISK_NONE, "a node with no signature taken");
    Node[41] = 1;
    /* A CD-ROM node instead (subtype 2): none. */
    Node[1] = 2;
    CHECK(BootDiskFromDevicePath(Path, sizeof Path, Id, &Length) == TAAJ_BOOT_DISK_NONE, "a CD's node taken");
    Node[1] = 1;
    /* A broken path (a node of length 0, or running past the limit):
     * stops, takes nothing. */
    Path[2] = 0;
    CHECK(BootDiskFromDevicePath(Path, sizeof Path, Id, &Length) == TAAJ_BOOT_DISK_NONE, "a node of length 0 walked on");
    Path[2] = 6;
    CHECK(BootDiskFromDevicePath(Path, 20, Id, &Length) == TAAJ_BOOT_DISK_NONE, "a node past the limit read");

    /* The fields where the header says, as the kernel reads them. */
    CHECK(__builtin_offsetof(TaajBootInfo_t, BootDiskKind) == 176, "BootDiskKind at 176");
    CHECK(__builtin_offsetof(TaajBootInfo_t, BootDiskLength) == 180, "BootDiskLength at 180");
    CHECK(__builtin_offsetof(TaajBootInfo_t, BootDiskId) == 184, "BootDiskId at 184");

    /* The TaajFS volume id (usb-volid-1). */
    volume_id_tests();
}

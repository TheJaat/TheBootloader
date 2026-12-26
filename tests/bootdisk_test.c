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

extern int read_disk_sector512(void *context, uint64_t sector, uint8_t *buffer);

/* A disk image of 64 sectors to find volumes on. */
static uint8_t Disk[64 * 512];

static int read_image(void *Context, uint64_t Sector, uint8_t *Buffer)
{
    (void)Context;
    if (Sector >= 64) return -1;
    for (int i = 0; i < 512; i++) Buffer[i] = Disk[Sector * 512 + i];
    return 0;
}

/* The volume's two slots at sector `First`: slot 0's id 0x30.., slot 1's
 * (the higher generation) 0x60... */
static void volume_at(uint32_t First)
{
    slot(Disk + First * 512, 20, 4, 0x10, 0x30);
    slot(Disk + (First + TAAJFS_SLOT1_SECTOR) * 512, 20, 5, 0x10, 0x60);
}

static void volume_on_disk_tests(void)
{
    uint8_t Id[16];
    uint64_t First;

    /* A whole-disk volume: TaajFS's magic in sector 0. */
    clear(Disk, sizeof Disk);
    volume_at(0);
    CHECK(BootDiskFindVolume(Disk, Disk + 512, read_image, 0, &First) == 1 && First == 0, "a whole-disk volume not found");
    CHECK(BootDiskVolumeIdOfDisk(Disk, Disk + 512, read_image, 0, Id) == 1 && Id[0] == 0x60, "a whole-disk volume's id: slot 1's, the higher generation");

    /* A stick: an MBR with the ISO's entry, then TaajFS (0x7F) at 20. */
    clear(Disk, sizeof Disk);
    Disk[510] = 0x55; Disk[511] = 0xAA;
    Disk[446 + 4] = 0x17; Disk[446 + 8] = 1; Disk[446 + 12] = 10;
    uint8_t *E = Disk + 446 + 16;
    E[4] = 0x7F; E[8] = 20; E[12] = 40;
    volume_at(20);
    CHECK(BootDiskFindVolume(Disk, Disk + 512, read_image, 0, &First) == 1 && First == 20, "an MBR's TaajFS partition not found");
    CHECK(BootDiskVolumeIdOfDisk(Disk, Disk + 512, read_image, 0, Id) == 1 && Id[0] == 0x60, "the stick's volume id not read");
    /* Slot 1 unreadable (past the image): slot 0's id. */
    E[8] = 60; E[12] = 4;
    CHECK(BootDiskFindVolume(Disk, Disk + 512, read_image, 0, &First) == 0, "a partition too small for two slots taken");
    E[8] = 56; E[12] = 9;
    slot(Disk + 56 * 512, 20, 4, 0x10, 0x30);
    CHECK(BootDiskVolumeIdOfDisk(Disk, Disk + 512, read_image, 0, Id) == 1 && Id[0] == 0x30, "slot 0 alone, slot 1 unreadable");
    /* No TaajFS partition: none. */
    E[4] = 0x83;
    CHECK(BootDiskVolumeIdOfDisk(Disk, Disk + 512, read_image, 0, Id) == 0, "a volume where there is none");

    /* A GPT disk: the protective MBR, the header, entries at sector 2
     * (128 bytes each), the ESP first and TaajFS second at sector 40. */
    clear(Disk, sizeof Disk);
    Disk[510] = 0x55; Disk[511] = 0xAA;
    Disk[446 + 4] = 0xEE;
    const char *Magic = "EFI PART";
    for (int i = 0; i < 8; i++) Disk[512 + i] = (uint8_t)Magic[i];
    Disk[512 + 72] = 2;               /* entries at sector 2 */
    Disk[512 + 80] = 128;             /* 128 of them */
    Disk[512 + 84] = 128;             /* 128 bytes each */
    uint8_t *Esp = Disk + 2 * 512;
    Esp[0] = 0x28; Esp[32] = 10; Esp[40] = 30;
    uint8_t *T = Disk + 2 * 512 + 128 * 5; /* the sixth entry: on sector 3 */
    for (int i = 0; i < 16; i++) T[i] = TaajfsGptType[i];
    T[32] = 40; T[40] = 63;
    volume_at(40);
    CHECK(BootDiskFindVolume(Disk, Disk + 512, read_image, 0, &First) == 1 && First == 40, "a GPT's TaajFS partition not found");
    CHECK(BootDiskVolumeIdOfDisk(Disk, Disk + 512, read_image, 0, Id) == 1 && Id[0] == 0x60, "the GPT disk's volume id not read");
    /* A header that says absurd sizes: nothing read. */
    Disk[512 + 84] = 100;
    CHECK(BootDiskFindVolume(Disk, Disk + 512, read_image, 0, &First) == 0, "entries of 100 bytes believed");
    Disk[512 + 84] = 128;
    /* The volume's slots damaged: found, but no id. */
    Disk[40 * 512 + TAAJFS_VOLUME_ID_CHECK] ^= 1;
    Disk[(40 + TAAJFS_SLOT1_SECTOR) * 512 + TAAJFS_VOLUME_ID_CHECK] ^= 1;
    CHECK(BootDiskVolumeIdOfDisk(Disk, Disk + 512, read_image, 0, Id) == 0 && BootDiskAllZero(Id, 16), "damaged slots gave an id");
    Disk[40 * 512 + TAAJFS_VOLUME_ID_CHECK] ^= 1;

    /* Through stage 2's BIOS reads (the simulated BIOS): the stick's
     * sectors, one at a time; a CD's are not 512 bytes: nothing. */
    disk_use(Disk, 64);
    wDiskSectorSize = 512;
    CHECK(BootDiskVolumeIdOfDisk(Disk, Disk + 512, read_disk_sector512, 0, Id) == 1 && Id[0] == 0x30, "stage 2's reads did not find the id");
    CHECK(!disk_broke_rule, "a read the BIOS does not take");
    wDiskSectorSize = 2048;
    CHECK(read_disk_sector512(0, 40, Id) == -1, "a CD read as 512-byte sectors");
    wDiskSectorSize = 512;
    CHECK(read_disk_sector512(0, 0x100000000ull, Disk) == -1, "a sector past 32 bits");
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
    /* A hybrid stick as OVMF gives it (read out of it, night-b19): ACPI,
     * PCI, USB, a CD-ROM node (entry 1, from 0xA8, 0x8000 sectors), and
     * in that a "hard drive" of its own, the boot image's FAT taken for
     * an MBR. That one's signature is not the stick's - whatever its
     * bytes - and the stick's path ends before the CD-ROM node. */
    {
        static uint8_t Stick[104] = {
            0x02, 0x01, 0x0c, 0x00, 0xd0, 0x41, 0x03, 0x0a, 0, 0, 0, 0,
            0x01, 0x01, 0x06, 0x00, 0x00, 0x03,
            0x03, 0x05, 0x06, 0x00, 0x00, 0x00,
            0x04, 0x02, 0x18, 0x00, 1, 0, 0, 0, 0xa8, 0, 0, 0, 0, 0, 0, 0, 0x00, 0x80, 0, 0, 0, 0, 0, 0,
            0x04, 0x01, 0x2a, 0x00, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x70, 0x23, 0, 0, 0, 0, 0, 0,
        };
        static uint8_t Out[104];
        Stick[88] = 1; Stick[89] = 1; Stick[90] = 0x7F; Stick[91] = 0xFF; Stick[92] = 4;
        CHECK(BootDiskFromDevicePath(Stick, sizeof Stick, Id, &Length) == TAAJ_BOOT_DISK_NONE, "a hybrid stick's path has no identity in it");
        Stick[72] = 0x55;
        CHECK(BootDiskFromDevicePath(Stick, sizeof Stick, Id, &Length) == TAAJ_BOOT_DISK_NONE, "the boot image's bytes taken for the stick's signature");
        CHECK(BootDiskWholeDiskPath(Stick, sizeof Stick, Out, sizeof Out) == 28 && Out[18] == 3 && Out[24] == 0x7F && Out[25] == 0xFF && Out[26] == 4,
              "the stick's own path not cut before its CD-ROM node");
    }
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
    CHECK(__builtin_offsetof(TaajBootInfo_t, BootVolumeIdLength) == 200, "BootVolumeIdLength at 200");
    CHECK(__builtin_offsetof(TaajBootInfo_t, BootVolumeId) == 204, "BootVolumeId at 204");
    /* boot-rng-1: the firmware's random bytes, after them. */
    CHECK(__builtin_offsetof(TaajBootInfo_t, RngSeed) == 224, "RngSeed at 224");
    CHECK(__builtin_offsetof(TaajBootInfo_t, RngSeedLength) == 232, "RngSeedLength at 232");
    /* platform-dev-1: what the memory map is, after them. */
    CHECK(__builtin_offsetof(TaajBootInfo_t, MemoryMapFlags) == 240, "MemoryMapFlags at 240");
    CHECK(sizeof(TaajBootInfo_t) == 248, "TaajBootInfo_t is 248 bytes");

    /* The whole disk's device path (UEFI, usb-volid-1): a PCI node, a
     * USB node, the hard-drive node, a file node, the end - cut before
     * the hard-drive node, an end put after. */
    {
        static uint8_t P[200], Out[64];
        clear(P, sizeof P);
        uint32_t At = 0;
        P[At] = 1; P[At + 1] = 1; P[At + 2] = 6; At += 6;               /* PCI */
        P[At] = 3; P[At + 1] = 5; P[At + 2] = 6; At += 6;               /* USB */
        uint32_t Hd = At;
        P[At] = 4; P[At + 1] = 1; P[At + 2] = 42; At += 42;             /* hard drive */
        P[At] = 4; P[At + 1] = 4; P[At + 2] = 8; At += 8;               /* file */
        P[At] = 0x7F; P[At + 1] = 0xFF; P[At + 2] = 4;
        CHECK(BootDiskWholeDiskPath(P, sizeof P, Out, sizeof Out) == Hd + 4, "the disk's path not cut before its partition");
        CHECK(Out[0] == 1 && Out[6] == 3 && Out[Hd] == 0x7F && Out[Hd + 1] == 0xFF && Out[Hd + 2] == 4, "the disk's path: its nodes, then the end");
        CHECK(BootDiskWholeDiskPath(P, sizeof P, Out, Hd + 3) == 0, "a path cut into too little room");
        CHECK(BootDiskWholeDiskPath(P, Hd + 10, Out, sizeof Out) == 0, "a node past the limit taken");
        P[Hd + 1] = 2;                                                  /* a CD's node: cut before it too */
        CHECK(BootDiskWholeDiskPath(P, sizeof P, Out, sizeof Out) == Hd + 4, "the disk's path not cut before its boot image");
        P[Hd + 1] = 3;                                                  /* neither */
        CHECK(BootDiskWholeDiskPath(P, sizeof P, Out, sizeof Out) == 0, "a path with no part of a disk in it cut");
        P[Hd + 1] = 2;
        P[2] = 2;                                                       /* a node shorter than 4 */
        CHECK(BootDiskWholeDiskPath(P, sizeof P, Out, sizeof Out) == 0, "a broken node walked over");
    }

    /* Where the volume is on the disk, and its id read through stage
     * 2's BIOS reads (usb-volid-1). */
    volume_on_disk_tests();

    /* The TaajFS volume id (usb-volid-1). */
    volume_id_tests();
}

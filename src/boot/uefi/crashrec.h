/* crashrec.h - the last boot's crash record, in a UEFI variable
 * (TheTaaJ K224, journal entry NNN; the layout agreed with TheJat-WSL in
 * the mailbox, their message 4 and MaK-WSL's 9).
 *
 * When TheTaaJ's kernel stops (a panic), it writes what it last said on
 * its console into a firmware variable, which keeps it while the machine
 * is off - memory (K188's record) is lost at power-off. The next boot's
 * loader reads it, checks it, deletes the variable, and hands the bytes
 * to the kernel in the boot info (`CrashRecord`, `CrashRecordSize`); the
 * kernel puts it in the system log as the last boot's crash.
 *
 *   the variable  "TaajCrash", vendor GUID
 *                 83d82157-5b8a-4eda-9c6d-ae5e827113c0, attributes
 *                 non-volatile + boot service + runtime
 *   its body      little-endian, packed:
 *       0   u32  magic, "TJCR" (the bytes 'T' 'J' 'C' 'R')
 *       4   u16  version, 1
 *       6   u16  the text's length, at most 1024
 *       8   u64  the boot's generation
 *      16   ...  the text: the last bytes of the kernel's console
 *     16+n  u32  CRC32 (IEEE, as zlib's) of everything before it
 *
 * A body whose size, magic, version, length or CRC is wrong is not a
 * record: the loader deletes the variable all the same (so that a bad
 * one is not met at every boot) and hands nothing on.
 *
 * Pure C on bytes, no firmware: stage 2's host tests run it
 * (bootloader/tests/crashrec_test.c). */

#ifndef TAAJ_CRASHREC_H
#define TAAJ_CRASHREC_H

#include <stdint.h>

#define CRASH_RECORD_MAGIC    0x52434A54u  /* "TJCR", read little-endian */
#define CRASH_RECORD_VERSION  1
#define CRASH_RECORD_TEXT_MAX 1024
#define CRASH_RECORD_HEADER   16
#define CRASH_RECORD_MAX      (CRASH_RECORD_HEADER + CRASH_RECORD_TEXT_MAX + 4)

#define CRASH_RECORD_NAME L"TaajCrash"
#define CRASH_RECORD_GUID \
    { 0x83d82157, 0x5b8a, 0x4eda, { 0x9c, 0x6d, 0xae, 0x5e, 0x82, 0x71, 0x13, 0xc0 } }

/* CRC32, IEEE 802.3's polynomial reflected (0xEDB88320), starting from
 * all ones and inverted at the end: zlib's crc32(). Bit by bit - a
 * kilobyte once a boot needs no table. */
static uint32_t CrashCrc32(const uint8_t *Bytes, uint32_t Length)
{
    uint32_t Crc = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < Length; i++) {
        Crc ^= Bytes[i];
        for (int Bit = 0; Bit < 8; Bit++) Crc = (Crc >> 1) ^ (0xEDB88320u & (0u - (Crc & 1)));
    }
    return ~Crc;
}

static uint32_t CrashLe32(const uint8_t *P) { return P[0] | (uint32_t)P[1] << 8 | (uint32_t)P[2] << 16 | (uint32_t)P[3] << 24; }
static uint16_t CrashLe16(const uint8_t *P) { return (uint16_t)(P[0] | P[1] << 8); }

/* Why a body is not a record, or CRASH_OK. */
enum {
    CRASH_OK = 0,
    CRASH_TOO_SHORT,
    CRASH_BAD_MAGIC,
    CRASH_BAD_VERSION,
    CRASH_BAD_LENGTH,
    CRASH_BAD_CRC,
};

/* Whether the `Size` bytes at `Body` are a whole record: CRASH_OK, or
 * why not. The text's length must make the body exactly `Size` bytes:
 * neither a cut record nor one with bytes after its CRC is believed. */
static int CrashRecordCheck(const uint8_t *Body, uint32_t Size)
{
    if (Size < CRASH_RECORD_HEADER + 4) return CRASH_TOO_SHORT;
    if (CrashLe32(Body) != CRASH_RECORD_MAGIC) return CRASH_BAD_MAGIC;
    if (CrashLe16(Body + 4) != CRASH_RECORD_VERSION) return CRASH_BAD_VERSION;
    uint32_t Text = CrashLe16(Body + 6);
    if (Text > CRASH_RECORD_TEXT_MAX || Size != CRASH_RECORD_HEADER + Text + 4) return CRASH_BAD_LENGTH;
    if (CrashCrc32(Body, CRASH_RECORD_HEADER + Text) != CrashLe32(Body + CRASH_RECORD_HEADER + Text)) return CRASH_BAD_CRC;
    return CRASH_OK;
}

/* Writes a record of `Text` (`Length` bytes, cut to the most a record
 * holds) for boot `Generation` into `Out` (CRASH_RECORD_MAX bytes);
 * returns its size. What the kernel's half writes - here for the tests,
 * and for the loader's test-only `crashrec=plant`. */
static uint32_t CrashRecordMake(uint8_t *Out, const uint8_t *Text, uint32_t Length, uint64_t Generation)
{
    if (Length > CRASH_RECORD_TEXT_MAX) Length = CRASH_RECORD_TEXT_MAX;
    uint32_t Fields[2] = { CRASH_RECORD_MAGIC, CRASH_RECORD_VERSION | Length << 16 };
    for (int i = 0; i < 8; i++) Out[i] = (uint8_t)(Fields[i / 4] >> (8 * (i % 4)));
    for (int i = 0; i < 8; i++) Out[8 + i] = (uint8_t)(Generation >> (8 * i));
    for (uint32_t i = 0; i < Length; i++) Out[CRASH_RECORD_HEADER + i] = Text[i];
    uint32_t Crc = CrashCrc32(Out, CRASH_RECORD_HEADER + Length);
    for (int i = 0; i < 4; i++) Out[CRASH_RECORD_HEADER + Length + i] = (uint8_t)(Crc >> (8 * i));
    return CRASH_RECORD_HEADER + Length + 4;
}

#endif /* TAAJ_CRASHREC_H */

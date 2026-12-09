/* crashrec_test.c - the crash record's checks (TheTaaJ K224): the UEFI
 * loader's crashrec.h, pure C, run here with stage 2's compiler. */

#include "harness.h"
#include "../src/boot/uefi/crashrec.h"

static uint8_t Body[CRASH_RECORD_MAX + 8];

void crashrec_tests(void)
{
    /* zlib's crc32 of "123456789" is 0xCBF43926 (the check value). */
    CHECK(CrashCrc32((const uint8_t *)"123456789", 9) == 0xCBF43926u, "CRC32 is not zlib's");

    const char *Text = "KERNEL PANIC: a test";
    uint32_t Size = CrashRecordMake(Body, (const uint8_t *)Text, 20, 0x0102030405060708ull);
    CHECK(Size == 16 + 20 + 4, "a record's size");
    CHECK(Body[0] == 'T' && Body[1] == 'J' && Body[2] == 'C' && Body[3] == 'R', "the magic is not TJCR");
    CHECK(Body[4] == 1 && Body[5] == 0 && Body[6] == 20 && Body[7] == 0, "version and length, little-endian");
    CHECK(Body[8] == 0x08 && Body[15] == 0x01, "the generation, little-endian");
    CHECK(CrashRecordCheck(Body, Size) == CRASH_OK, "a whole record refused");

    /* Every single changed byte is caught: header fields by their own
     * checks, the text and the CRC by the CRC. */
    for (uint32_t i = 0; i < Size; i++) {
        Body[i] ^= 0x40;
        CHECK(CrashRecordCheck(Body, Size) != CRASH_OK, "a changed byte not caught");
        Body[i] ^= 0x40;
    }
    /* Cut anywhere, or with bytes after it: refused. */
    for (uint32_t Cut = 0; Cut < Size; Cut++)
        CHECK(CrashRecordCheck(Body, Cut) != CRASH_OK, "a cut record taken");
    CHECK(CrashRecordCheck(Body, Size + 1) == CRASH_BAD_LENGTH, "a record with a byte after its CRC taken");
    CHECK(CrashRecordCheck(Body, 3) == CRASH_TOO_SHORT, "three bytes taken");

    Body[4] = 2;
    CHECK(CrashRecordCheck(Body, Size) == CRASH_BAD_VERSION, "version 2 taken");
    Body[4] = 1;

    /* The longest text, and one longer, cut to it. */
    static uint8_t Long[CRASH_RECORD_TEXT_MAX + 100];
    for (uint32_t i = 0; i < sizeof Long; i++) Long[i] = (uint8_t)('a' + i % 26);
    Size = CrashRecordMake(Body, Long, sizeof Long, 7);
    CHECK(Size == CRASH_RECORD_MAX, "a long text not cut to 1024 bytes");
    CHECK(CrashRecordCheck(Body, Size) == CRASH_OK, "the longest record refused");
    Body[6] = 0x01; Body[7] = 0x04;  /* 1025 */
    CHECK(CrashRecordCheck(Body, Size) == CRASH_BAD_LENGTH, "a length over 1024 taken");

    /* An empty text is a record. */
    Size = CrashRecordMake(Body, Long, 0, 0);
    CHECK(Size == 20 && CrashRecordCheck(Body, Size) == CRASH_OK, "an empty record refused");
}

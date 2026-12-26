/* textsize.h - stage 2's text screen size from the BIOS's own counts
 * (TheTaaJ K133, k133-k106-2). Pure C, host-tested
 * (tests/bootmenu_test.c); print.c reads the BIOS data area and asks
 * this what to use.
 *
 * The BIOS keeps the text mode's columns at 0040:004A and its rows less
 * one at 0040:0084. Taken as they are, a BIOS that says 255 columns and
 * 100 rows would have print.c write 25,500 cells - 51,000 bytes from
 * 0xB8000, past the 32 KiB of colour text memory (0xB8000-0xBFFFF) and
 * on into the video BIOS's ROM area at 0xC0000. So the rows are cut to
 * what fits in 32 KiB at two bytes a cell; counts that make no sense
 * give mode 3's 80 x 25. */

#ifndef TAAJ_TEXTSIZE_H
#define TAAJ_TEXTSIZE_H

#include <stdint.h>

/* Colour text memory's cells: 32 KiB, two bytes each. */
#define TEXTSIZE_CELLS (32768 / 2)

/* The screen's columns and rows from the BIOS's counts: Columns as the
 * word at 0040:004A, LastRow as the byte at 0040:0084 (rows less one). */
static void TextSize(uint32_t Columns, uint32_t LastRow, int *OutColumns, int *OutRows)
{
    uint32_t C = Columns >= 20 && Columns <= 255 ? Columns : 80;
    uint32_t R = LastRow >= 9 && LastRow < 100 ? LastRow + 1 : 25;
    if (C * R > TEXTSIZE_CELLS) R = TEXTSIZE_CELLS / C;
    *OutColumns = (int)C;
    *OutRows = (int)R;
}

#endif

/* masktoken.h - a command line as the boot menus show it, each
 * "token=" value hidden (TheTaaJ K225, k225-rest-2's third review). A
 * kernel booted with netdebug=...,token=HEX has a secret on its command
 * line; the menus list each entry's line on the screen and the serial
 * port, which may be logged, so the value is shown "(hidden)", as the
 * kernel's own boot log shows it (netdebug::masked). Only the listing:
 * the line given to the kernel, and the one being edited at the
 * console, are as they are.
 *
 * Pure C, no library: stage 2 (bootmenu.h) and the UEFI loader
 * (uefi/menu.h) both use it; the host tests (tests/bootmenu_test.c)
 * check it. */

#ifndef TAAJ_MASKTOKEN_H
#define TAAJ_MASKTOKEN_H

#include <stdint.h>

/* Line into Out (Size bytes, zero-ended, cut to fit), each value after
 * "token=" - up to a comma, a space, a tab or the end - written as
 * "(hidden)". */
static inline void MaskToken(const char *Line, char *Out, uint32_t Size)
{
    static const char Word[] = "token=", Hidden[] = "(hidden)";
    uint32_t At = 0;
    if (Size == 0) return;
    while (*Line && At + 1 < Size) {
        uint32_t N = 0;
        while (N < 6 && Line[N] == Word[N]) N++;
        if (N < 6) {
            Out[At++] = *Line++;
            continue;
        }
        for (N = 0; N < 6 && At + 1 < Size; N++) Out[At++] = Word[N];
        Line += 6;
        if (*Line && *Line != ',' && *Line != ' ' && *Line != '\t') {
            for (N = 0; Hidden[N] && At + 1 < Size; N++) Out[At++] = Hidden[N];
            while (*Line && *Line != ',' && *Line != ' ' && *Line != '\t') Line++;
        }
    }
    Out[At] = 0;
}

#endif

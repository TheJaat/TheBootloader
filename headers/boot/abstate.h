/* abstate.h - the A/B state's text (TheTaaJ K132), for both loaders:
 * the UEFI one (uefi/ab.h) and the BIOS one (stage2/fat.c). Only the
 * text: reading and writing the file is each loader's own.
 *
 * \kernel\boot.state, 32 bytes of text, always written whole and at
 * that size:
 *
 *     good=a try=b left=1
 *
 *   good   the kernel that last booted and was marked good: a or b
 *   try    a new kernel to be tried, or - for none
 *   left   how many more times it may be tried (0-9)
 *
 * What a loader does with it is in uefi/ab.h. TheTaaJ writes the same
 * format (user/src/bin/kernels.rs).
 *
 * `static inline`: a loader that uses only some of these must still
 * build with -Werror (an unused plain static function is a warning). */

#ifndef TAAJ_ABSTATE_H
#define TAAJ_ABSTATE_H

#define AB_STATE_SIZE 32

typedef struct {
    char Good;   /* 'a' or 'b' */
    char Try;    /* 'a', 'b' or '-' */
    int  Left;   /* 0-9 */
} AbState;

/* The character after `Key` (e.g. "good=") in Text, or 0. */
static inline char AbField(const char *Text, unsigned int Size, const char *Key)
{
    unsigned int KeyLength = 0;
    while (Key[KeyLength]) KeyLength++;
    for (unsigned int At = 0; At + KeyLength < Size; At++) {
        unsigned int N = 0;
        while (N < KeyLength && Text[At + N] == Key[N]) N++;
        if (N == KeyLength && (At == 0 || Text[At - 1] == ' ')) return Text[At + KeyLength];
    }
    return 0;
}

/* Reads boot.state's text: 1 if it is whole and sensible. */
static inline int AbParse(const char *Text, unsigned int Size, AbState *State)
{
    char Good = AbField(Text, Size, "good=");
    char Try = AbField(Text, Size, "try=");
    char Left = AbField(Text, Size, "left=");
    if ((Good != 'a' && Good != 'b') || (Try != 'a' && Try != 'b' && Try != '-') || Left < '0' || Left > '9')
        return 0;
    State->Good = Good;
    State->Try = Try;
    State->Left = Left - '0';
    return 1;
}

/* The state as boot.state holds it: 31 characters and a newline. */
static inline void AbFormat(const AbState *State, char Out[AB_STATE_SIZE])
{
    const char Pattern[] = "good=? try=? left=?";
    unsigned int N = 0;
    for (; Pattern[N]; N++) Out[N] = Pattern[N];
    Out[5] = State->Good;
    Out[11] = State->Try;
    Out[18] = (char)('0' + State->Left);
    for (; N < AB_STATE_SIZE - 1; N++) Out[N] = ' ';
    Out[AB_STATE_SIZE - 1] = '\n';
}

#endif

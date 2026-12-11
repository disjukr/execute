/* Use the real x64 NTDLL exports and Windows RTL_BITMAP layout. */
typedef unsigned ULONG;
typedef unsigned long long ULONGLONG;
typedef unsigned char BOOLEAN;
typedef signed char CCHAR;
typedef struct { ULONG size; ULONG *buffer; } RTL_BITMAP;

#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(void) RtlInitializeBitMap(RTL_BITMAP *, ULONG *, ULONG);
IMPORT(void) RtlSetAllBits(RTL_BITMAP *);
IMPORT(void) RtlClearAllBits(RTL_BITMAP *);
IMPORT(void) RtlSetBits(RTL_BITMAP *, ULONG, ULONG);
IMPORT(void) RtlSetBit(RTL_BITMAP *, ULONG);
IMPORT(void) RtlClearBits(RTL_BITMAP *, ULONG, ULONG);
IMPORT(BOOLEAN) RtlAreBitsSet(const RTL_BITMAP *, ULONG, ULONG);
IMPORT(BOOLEAN) RtlAreBitsClear(const RTL_BITMAP *, ULONG, ULONG);
IMPORT(ULONG) RtlFindSetBits(const RTL_BITMAP *, ULONG, ULONG);
IMPORT(ULONG) RtlFindClearBits(const RTL_BITMAP *, ULONG, ULONG);
IMPORT(ULONG) RtlFindSetBitsAndClear(RTL_BITMAP *, ULONG, ULONG);
IMPORT(ULONG) RtlFindClearBitsAndSet(RTL_BITMAP *, ULONG, ULONG);
IMPORT(ULONG) RtlNumberOfSetBits(const RTL_BITMAP *);
IMPORT(ULONG) RtlNumberOfClearBits(const RTL_BITMAP *);
IMPORT(ULONGLONG) RtlNumberOfSetBitsUlongPtr(ULONGLONG);
IMPORT(CCHAR) RtlFindMostSignificantBit(ULONGLONG);
IMPORT(CCHAR) RtlFindLeastSignificantBit(ULONGLONG);
IMPORT(ULONG) RtlFindNextForwardRunSet(const RTL_BITMAP *, ULONG, ULONG *);
IMPORT(ULONG) RtlFindNextForwardRunClear(const RTL_BITMAP *, ULONG, ULONG *);
IMPORT(void) ExitProcess(ULONG);

static const ULONG guard_pattern = 0x1234abcd;
static const ULONG readonly[2] = {1, 0};

void start(void)
{
    ULONG words[4];
    RTL_BITMAP bitmap;
    words[3] = guard_pattern;
    RtlInitializeBitMap(&bitmap, words, 70);
    if (bitmap.size != 70 || bitmap.buffer != words) ExitProcess(1);
    RtlSetAllBits(&bitmap);
    if (RtlNumberOfSetBits(&bitmap) != 70 || RtlNumberOfClearBits(&bitmap) ||
        words[3] != guard_pattern) ExitProcess(2);
    RtlClearAllBits(&bitmap);
    if (RtlNumberOfSetBits(&bitmap) || RtlNumberOfClearBits(&bitmap) != 70 ||
        words[3] != guard_pattern) ExitProcess(3);

    /* Cross a word boundary and end in a partial last word. */
    RtlSetBit(&bitmap, 69);
    RtlSetBit(&bitmap, 70);
    if (words[2] != 32 || words[3] != guard_pattern) ExitProcess(30);
    RtlSetBits(&bitmap, 29, 7);
    RtlSetBits(&bitmap, 64, 6);
    if (words[0] != 0xe0000000u || words[1] != 15 || words[2] != 63 ||
        RtlNumberOfSetBits(&bitmap) != 13 || RtlNumberOfClearBits(&bitmap) != 57)
        ExitProcess(4);
    if (!RtlAreBitsSet(&bitmap, 29, 7) || RtlAreBitsSet(&bitmap, 28, 8) ||
        !RtlAreBitsClear(&bitmap, 36, 28) || RtlAreBitsClear(&bitmap, 36, 29))
        ExitProcess(5);
    RtlSetBits(&bitmap, 69, 2);
    RtlClearBits(&bitmap, 70, 1);
    if (words[2] != 63 || RtlAreBitsSet(&bitmap, 69, 2) ||
        RtlAreBitsClear(&bitmap, 70, 1) || RtlNumberOfSetBits(&bitmap) != 13)
        ExitProcess(6);

    if (RtlFindSetBits(&bitmap, 7, 40) != 29 || RtlFindClearBits(&bitmap, 28, 36) != 36 ||
        RtlFindSetBits(&bitmap, 8, 0) != ~0u) ExitProcess(7);
    if (RtlFindSetBitsAndClear(&bitmap, 7, 29) != 29 ||
        !RtlAreBitsClear(&bitmap, 29, 7)) ExitProcess(8);
    if (RtlFindClearBitsAndSet(&bitmap, 5, 32) != 32 ||
        !RtlAreBitsSet(&bitmap, 32, 5)) ExitProcess(9);
    RtlClearBits(&bitmap, 33, 3);
    if (words[1] != 17 || RtlNumberOfSetBits(&bitmap) != 8) ExitProcess(10);
    ULONG pos = ~0u;
    if (RtlFindNextForwardRunSet(&bitmap, 8, &pos) != 1 || pos != 32) ExitProcess(11);
    if (RtlFindNextForwardRunClear(&bitmap, 8, &pos) != 24 || pos != 8) ExitProcess(12);
    if (RtlFindMostSignificantBit(0x8000000100000000ull) != 63 ||
        RtlFindLeastSignificantBit(0x8000000100000000ull) != 32 ||
        RtlFindMostSignificantBit(0) != -1 || RtlFindLeastSignificantBit(0) != -1)
        ExitProcess(13);
    if (words[3] != guard_pattern) ExitProcess(14);
    if (RtlNumberOfSetBitsUlongPtr(0) || RtlNumberOfSetBitsUlongPtr(~0ull)!=64 ||
        RtlNumberOfSetBitsUlongPtr(0x8000000100000000ull)!=2 ||
        RtlNumberOfSetBitsUlongPtr(0xffffffff00000001ull)!=33) ExitProcess(15);
    ExitProcess(42);
}

void write_readonly(void)
{
    RTL_BITMAP bitmap;
    RtlInitializeBitMap(&bitmap, (ULONG *)readonly, 63);
    RtlSetBits(&bitmap, 2, 1);
    ExitProcess(1);
}

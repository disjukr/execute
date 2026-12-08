typedef unsigned long long SIZE_T;
typedef unsigned char BYTE;
typedef unsigned ULONG;

#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(void) RtlCopyMemory(void *, const void *, SIZE_T);
IMPORT(void) RtlCopyMemoryNonTemporal(void *, const void *, SIZE_T);
IMPORT(void) RtlMoveMemory(void *, const void *, SIZE_T);
IMPORT(void) RtlFillMemory(void *, SIZE_T, BYTE);
IMPORT(void) RtlZeroMemory(void *, SIZE_T);
IMPORT(SIZE_T) RtlCompareMemory(const void *, const void *, SIZE_T);
IMPORT(SIZE_T) RtlCompareMemoryUlong(const void *, SIZE_T, ULONG);
IMPORT(void) RtlFillMemoryUlong(ULONG *, ULONG, ULONG);
IMPORT(void) ExitProcess(ULONG);

#define PAGE 4096
__declspec(align(PAGE)) static BYTE source[2 * PAGE];
__declspec(align(PAGE)) static BYTE output[2 * PAGE];

void start(void)
{
    BYTE *src = source + PAGE - 6, *dst = output + PAGE - 5;
    static const BYTE value[] = {0x39, 'A', 'B', 'C', 'D', 'E', 'F', 'G', 0, 0xff, 0x80};
    RtlFillMemory(src - 1, 18, 0xa5);
    RtlFillMemory(dst - 1, 18, 0xca);
    RtlCopyMemory(src, value, sizeof(value));
    RtlCopyMemoryNonTemporal(dst, src, sizeof(value));
    if (RtlCompareMemory(src, dst, sizeof(value)) != sizeof(value) ||
        RtlCompareMemory(value, dst, sizeof(value)) != sizeof(value) ||
        RtlCompareMemory(src, dst, sizeof(value) + 1) != sizeof(value) ||
        src[-1] != 0xa5 || dst[-1] != 0xca || dst[sizeof(value)] != 0xca) ExitProcess(1);

    RtlMoveMemory(dst + 2, dst, sizeof(value));
    if (RtlCompareMemory(value, dst + 2, sizeof(value)) != sizeof(value)) ExitProcess(2);
    RtlMoveMemory(dst, dst + 2, sizeof(value));
    if (RtlCompareMemory(value, dst, sizeof(value)) != sizeof(value)) ExitProcess(3);
    RtlMoveMemory(dst, dst, sizeof(value));
    if (RtlCompareMemory(value, dst, sizeof(value)) != sizeof(value)) ExitProcess(4);

    RtlZeroMemory(dst, sizeof(value));
    for (int i = 0; i < sizeof(value); i++) if (dst[i]) ExitProcess(5);
    if (dst[-1] != 0xca || dst[sizeof(value) + 2] != 0xca ||
        RtlCompareMemory(0, 0, 0) || RtlCompareMemoryUlong(0, 3, 0))
        ExitProcess(6);

    ULONG *words = (ULONG *)(output + PAGE - 4);
    RtlFillMemory(words, 16, 0x55);
    RtlFillMemoryUlong(words, 11, 0x11223344);
    if (words[0] != 0x11223344 || words[1] != 0x11223344 || words[2] != 0x55555555 ||
        words[3] != 0x55555555 || RtlCompareMemoryUlong(words, 15, 0x11223344) != 8 ||
        RtlCompareMemoryUlong(words + 1, 7, 0x11223344) != 4)
        ExitProcess(7);
    ExitProcess(42);
}

void write_readonly(void)
{
    RtlFillMemory((void *)0x7ffe0000, 1, 0x55);
    ExitProcess(99);
}

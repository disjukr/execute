typedef unsigned char BYTE;
typedef unsigned short USHORT;
typedef unsigned ULONG;
#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(unsigned) RtlGetCompressionWorkSpaceSize(USHORT, ULONG *, ULONG *);
IMPORT(unsigned) RtlDecompressBuffer(USHORT, BYTE *, ULONG, const BYTE *, ULONG, ULONG *);
IMPORT(unsigned) RtlDecompressFragment(USHORT, BYTE *, ULONG, const BYTE *, ULONG, ULONG, ULONG *, void *);
IMPORT(void) ExitProcess(ULONG);

#define CHUNK 0x1000
#define LZNT1 2
#define XPRESS 3
#define INVALID_PARAMETER 0xc000000du
#define ACCESS_VIOLATION 0xc0000005u
#define BAD_COMPRESSION_BUFFER 0xc0000242u
#define UNSUPPORTED_COMPRESSION 0xc000025fu

/* Compressed: literal 'A' plus a distance-one, six-byte back-reference.
 * Then a literal chunk 'XYZ' and the optional end-of-stream marker. */
static const BYTE packed[] = {3, 0xb0, 2, 'A', 3, 0, 2, 0x30, 'X', 'Y', 'Z', 0, 0};
/* A reference before any output exists is invalid. */
static const BYTE invalid[] = {2, 0xb0, 1, 0, 0};
static BYTE output[CHUNK + 8];
static BYTE workspace[CHUNK];

void start(void)
{
    ULONG requested = 0, n = 0;
    if (RtlGetCompressionWorkSpaceSize(LZNT1, 0, &requested) ||
        requested != sizeof(workspace)) ExitProcess(1);
    if (RtlDecompressBuffer(LZNT1, output, sizeof(output), packed, sizeof(packed), &n) ||
        n != CHUNK + 3) ExitProcess(2);
    for (int i = 0; i < 7; ++i) if (output[i] != 'A') ExitProcess(3);
    for (int i = 7; i < CHUNK; ++i) if (output[i]) ExitProcess(4);
    if (output[CHUNK] != 'X' || output[CHUNK + 1] != 'Y' || output[CHUNK + 2] != 'Z')
        ExitProcess(5);

    output[4] = 0xaa;
    if (RtlDecompressFragment(LZNT1, output, 4, packed, sizeof(packed), 3, &n, workspace) ||
        n != 4 || output[0] != 'A' || output[3] != 'A' || output[4] != 0xaa) ExitProcess(6);
    if (RtlDecompressFragment(LZNT1, output, 4, packed, sizeof(packed), CHUNK + 1, &n, workspace) ||
        n != 2 || output[0] != 'Y' || output[1] != 'Z' || output[2] != 'A') ExitProcess(7);
    if (RtlDecompressBuffer(LZNT1, output, 2, packed, sizeof(packed), &n) ||
        n != 2 || output[0] != 'A' || output[1] != 'A') ExitProcess(8);

    if (RtlDecompressBuffer(LZNT1, output, 4, invalid, sizeof(invalid), &n) != BAD_COMPRESSION_BUFFER ||
        RtlDecompressBuffer(LZNT1, output, 4, packed, 5, &n) != BAD_COMPRESSION_BUFFER ||
        RtlDecompressFragment(LZNT1, output, 4, packed, sizeof(packed), 1, &n, 0) != ACCESS_VIOLATION)
        ExitProcess(9);
    if (RtlGetCompressionWorkSpaceSize(XPRESS, 0, &requested) != UNSUPPORTED_COMPRESSION ||
        RtlDecompressBuffer(XPRESS, output, 4, packed, sizeof(packed), &n) != UNSUPPORTED_COMPRESSION ||
        RtlDecompressBuffer(0, output, 4, packed, sizeof(packed), &n) != INVALID_PARAMETER)
        ExitProcess(10);
    ExitProcess(42);
}

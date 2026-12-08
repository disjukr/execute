typedef unsigned short USHORT;
typedef short SHORT;
typedef unsigned char BYTE;
typedef unsigned UINT;
typedef int LONG;
typedef int BOOL;
typedef struct { LONG x, y; } POINT;
#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(SHORT) NtUserGetAsyncKeyState(int);
IMPORT(BOOL) NtUserGetCursorPos(POINT *);
IMPORT(void) ExitProcess(UINT);
static __declspec(align(4096)) BYTE two_pages[8192];

void start(void)
{
    if (NtUserGetAsyncKeyState(-1) || NtUserGetAsyncKeyState(256)) ExitProcess(1);
    if (NtUserGetAsyncKeyState(65)) ExitProcess(2);
    if ((USHORT)NtUserGetAsyncKeyState(65) != 0x8001) ExitProcess(3);
    if ((USHORT)NtUserGetAsyncKeyState(65) != 0x8000) ExitProcess(4);
    if (NtUserGetAsyncKeyState(65)) ExitProcess(5);
    if (NtUserGetAsyncKeyState(65) != 1 || NtUserGetAsyncKeyState(65)) ExitProcess(6);
    struct { POINT point; UINT canary[2]; } out={{0,0},{0x12345678,0xabcdef00}};
    if (NtUserGetCursorPos(0) || !NtUserGetCursorPos(&out.point) ||
        out.point.x != -18 || out.point.y != 57 ||
        out.canary[0] != 0x12345678 || out.canary[1] != 0xabcdef00) ExitProcess(7);
    BYTE *edge = two_pages+4094;
    static const BYTE expected[8] = {0xee,0xff,0xff,0xff, 0x39,0,0,0};
    edge[-1] = 0x12;
    edge[8] = 0x34;
    if (!NtUserGetCursorPos((POINT *)edge) || edge[-1] != 0x12 || edge[8] != 0x34) ExitProcess(9);
    for (UINT i=0; i<8; ++i) if (edge[i] != expected[i]) ExitProcess(10);
    if (NtUserGetCursorPos(&out.point) || out.point.x != -18 || out.point.y != 57)
        ExitProcess(8); /* The provider refused this read. */
    ExitProcess(42);
}

typedef unsigned char BYTE;
typedef unsigned short USHORT;
typedef unsigned ULONG;
typedef unsigned long long U64;

typedef struct __declspec(align(16)) {
    U64 homes[6];
    ULONG flags, mxcsr;
    USHORT segments[6];
    ULONG eflags;
    BYTE debug[0x30];
    U64 regs[16];
    U64 rip;
    USHORT fpuControl, fpuStatus;
    BYTE tag, reservedTag;
    USHORT fpuOpcode;
    BYTE fpuPointers[16];
    ULONG savedMxcsr, savedMxcsrMask;
    U64 st0Significand;
    USHORT st0Exponent;
    BYTE stRemainder[118];
    U64 xmm[16][2];
    BYTE tail[0x230];
} Context;

_Static_assert(sizeof(Context) == 0x4d0, "AMD64 CONTEXT size");
_Static_assert(__builtin_offsetof(Context, regs) == 0x78, "AMD64 register offset");
_Static_assert(__builtin_offsetof(Context, xmm) == 0x1a0, "AMD64 XMM offset");

struct observed {
    U64 rsp, rip;
    ULONG eflags;
    USHORT segments[6], fpuControl;
};
struct observed observed;
static Context ctx;
extern void capture(Context *);
__declspec(dllimport) void __stdcall ExitProcess(ULONG);

void start(void)
{
    static const U64 values[16] = {
        0x8877665544332211ull, 0, 0x102, 0x103, 0, 0x105, 0x106, 0x107,
        0x108, 0x109, 0x10a, 0x10b, 0x10c, 0x10d, 0x10e, 0x10f
    };
    ctx.homes[0] = 0x12345678;
    ctx.tail[0] = 0x55;
    capture(&ctx);
    if (ctx.flags != 0x10000f || ctx.eflags != observed.eflags ||
        (ctx.eflags & 0x41) != 0x41) ExitProcess(1);
    for (unsigned i = 0; i != 6; ++i)
        if (ctx.segments[i] != observed.segments[i]) ExitProcess(2);
    if (!ctx.segments[0] || !ctx.segments[5]) ExitProcess(3);
    for (unsigned i = 0; i != 16; ++i)
    {
        U64 expected = i == 1 ? (U64)&ctx : i == 4 ? observed.rsp : values[i];
        if (ctx.regs[i] != expected) ExitProcess(10+i);
    }
    if (ctx.rip != observed.rip) ExitProcess(26);
    if (ctx.fpuControl != observed.fpuControl) ExitProcess(29);
    if (ctx.st0Significand != 0x8000000000000000ull || ctx.st0Exponent != 0x3fff)
        ExitProcess(30);
    if (ctx.mxcsr != 0x3f80 || ctx.savedMxcsr != 0x3f80 ||
        ctx.xmm[0][0] != 0x1111222233334444ull || ctx.xmm[0][1] != 0x5555666677778888ull ||
        ctx.xmm[15][0] != 0x9999aaaabbbbccccull || ctx.xmm[15][1] != 0xddddeeeeffff0001ull)
        ExitProcess(27);
    if (ctx.homes[0] != 0x12345678 || ctx.tail[0] != 0x55) ExitProcess(28);
    ExitProcess(42);
}

typedef unsigned char BYTE;
typedef unsigned ULONG;
typedef unsigned long long U64;
typedef struct { ULONG begin, end, unwind; } RuntimeFunction;
typedef struct __declspec(align(16)) {
    BYTE header[0x78];
    U64 regs[16]; /* RAX, RCX, RDX, RBX, RSP, ... */
    U64 ip;
    BYTE legacy[0xa0];
    U64 xmm[16][2];
    BYTE tail[0x230];
} Context;
typedef struct { U64 (*floating[16])[2]; U64 *integer[16]; } RegisterPointers;
_Static_assert(sizeof(Context) == 0x4d0, "AMD64 context size");
_Static_assert(__builtin_offsetof(Context, xmm) == 0x1a0, "AMD64 XMM offset");

#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(RuntimeFunction *) RtlLookupFunctionEntry(U64, U64 *, void *);
IMPORT(void *) RtlVirtualUnwind(ULONG, U64, U64, RuntimeFunction *, Context *, void **, U64 *, RegisterPointers *);
IMPORT(void) ExitProcess(ULONG);
extern void virtual_probe(void);
extern void virtual_probe_after_push(void);
extern void virtual_probe_body(void);
extern void virtual_probe_epilogue_adjust(void);
extern void virtual_probe_handler(void);

#define RBX 3
#define RSP 4
#define EHANDLER 1

static void init(Context *ctx, RegisterPointers *pointers, const U64 *stack)
{
    ctx->ip = 0xcafe;
    ctx->regs[RSP] = (U64)stack;
    ctx->regs[RBX] = 0;
    ctx->xmm[6][0] = 0x55;
    ctx->xmm[6][1] = 0xaa;
    pointers->integer[RBX] = 0;
    pointers->floating[6] = 0;
}

void start(void)
{
    U64 base = 0;
    RuntimeFunction *f = RtlLookupFunctionEntry((U64)virtual_probe_body, &base, 0);
    if (!f || base + f->begin != (U64)virtual_probe) ExitProcess(1);
    __declspec(align(16)) U64 stack[12];
    stack[4] = 0xabcdef0011223344ULL;
    stack[5] = 0x1234567887654321ULL;
    stack[8] = 0x246800001357ULL;
    stack[9] = 0x1122334455667788ULL;
    Context ctx;
    RegisterPointers saved;
    U64 frame = 0;
    void *handlerData = 0;

    init(&ctx, &saved, stack);
    void *handler = RtlVirtualUnwind(EHANDLER, base, (U64)virtual_probe_body, f, &ctx,
                                     &handlerData, &frame, &saved);
    if (handler != (void *)virtual_probe_handler ||
        !handlerData || *(ULONG *)handlerData != 0x1234fedc ||
        ctx.ip != stack[9] || ctx.regs[RSP] != (U64)&stack[10] || frame != (U64)stack ||
        ctx.regs[RBX] != stack[8] || saved.integer[RBX] != &stack[8] ||
        ctx.xmm[6][0] != stack[4] || ctx.xmm[6][1] != stack[5] ||
        saved.floating[6] != (U64 (*)[2])&stack[4]) ExitProcess(2);

    init(&ctx, &saved, &stack[8]);
    if (RtlVirtualUnwind(EHANDLER, base, (U64)virtual_probe_after_push, f, &ctx,
                         &handlerData, &frame, &saved) ||
        frame != (U64)&stack[8] || ctx.ip != stack[9] || ctx.regs[RSP] != (U64)&stack[10] ||
        ctx.regs[RBX] != stack[8] || saved.integer[RBX] != &stack[8] ||
        ctx.xmm[6][0] != 0x55 || saved.floating[6]) ExitProcess(3);

    init(&ctx, &saved, stack);
    if (RtlVirtualUnwind(EHANDLER, base, (U64)virtual_probe_epilogue_adjust, f, &ctx,
                         &handlerData, &frame, &saved) ||
        frame != (U64)stack || ctx.ip != stack[9] || ctx.regs[RSP] != (U64)&stack[10] ||
        ctx.regs[RBX] != stack[8] || saved.integer[RBX] != &stack[8] ||
        ctx.xmm[6][0] != 0x55 || saved.floating[6]) ExitProcess(4);

    init(&ctx, &saved, &stack[9]);
    handlerData = (void *)0xbabe;
    if (RtlVirtualUnwind(EHANDLER, base, (U64)virtual_probe_body, 0, &ctx,
                         &handlerData, &frame, &saved) ||
        ctx.ip != stack[9] || ctx.regs[RSP] != (U64)&stack[10] ||
        frame != (U64)&stack[9] || handlerData || saved.integer[RBX]) ExitProcess(5);

    static const BYTE invalid_unwind_version[] = {3, 0, 0, 0};
    RuntimeFunction invalid = {f->begin, f->end, (ULONG)((U64)invalid_unwind_version - base)};
    init(&ctx, &saved, stack);
    if (RtlVirtualUnwind(0, base, (U64)virtual_probe_body, &invalid, &ctx,
                         &handlerData, &frame, &saved) ||
        ctx.ip || ctx.regs[RSP] != (U64)stack || saved.integer[RBX]) ExitProcess(6);
    ExitProcess(42);
}

#include "ntstatus.h"
#include "windef.h"
#include "winternl.h"

__declspec(dllimport) void WINAPI ExitProcess(UINT);
__declspec(dllimport) ULONG WINAPI RtlGetCurrentServiceSessionId(void);
static DECLSPEC_ALIGN(16) BYTE source[0x500], destination[0x500];
static struct
{
    CONTEXT_EX context;
    XSAVE_AREA_HEADER header;
    BYTE data[128];
} test_xstate;
static XSTATE_CONFIGURATION config;

_Static_assert(sizeof(CONTEXT) == 0x4d0, "AMD64 context layout");
_Static_assert(sizeof(CONTEXT_EX) == 0x20, "AMD64 extended-record layout");
_Static_assert(sizeof(XSAVE_AREA_HEADER) == 0x40, "XSAVE header layout");

void start(void)
{
    CONTEXT_EX *src_ex = NULL, *dst_ex = NULL;
    CONTEXT *src, *dst;
    ULONG len = 0x1234;
    if (RtlGetCurrentServiceSessionId()) ExitProcess(90);

    if (RtlGetExtendedContextLength(0, &len) != STATUS_INVALID_PARAMETER || len != 0x1234 ||
        RtlGetExtendedContextLength(CONTEXT_FULL, &len) || len != 0x4ff ||
        RtlGetExtendedContextLength2(CONTEXT_FULL, &len, 0) || len != 0x4ff) ExitProcess(1);
    if (RtlGetEnabledExtendedFeatures(~(ULONG64)0) ||
        RtlGetExtendedContextLength2(CONTEXT_XSTATE, &len, ~(ULONG64)0) != STATUS_NOT_SUPPORTED ||
        len != 0x4ff ||
        RtlInitializeExtendedContext2(source, CONTEXT_XSTATE, &src_ex, ~(ULONG64)0) != STATUS_NOT_SUPPORTED ||
        src_ex) ExitProcess(2);
    if (RtlInitializeExtendedContext(source + 1, CONTEXT_FULL, &src_ex) ||
        RtlInitializeExtendedContext2(destination + 2, CONTEXT_CONTROL, &dst_ex, 0)) ExitProcess(3);

    src = RtlLocateLegacyContext(src_ex, &len);
    dst = RtlLocateLegacyContext(dst_ex, NULL);
    if ((BYTE *)src != source+16 || (BYTE *)dst != destination+16 || len != 0x4d0 ||
        (BYTE *)src_ex != source+16+0x4d0 || (BYTE *)dst_ex != destination+16+0x4d0 ||
        src_ex->All.Offset != -0x4d0 || src_ex->All.Length != 0x4f0 ||
        src_ex->XState.Offset != 33 || src_ex->XState.Length != 0 ||
        src->ContextFlags != CONTEXT_FULL || dst->ContextFlags != CONTEXT_CONTROL) ExitProcess(4);

    src->Rax = 0x1122334455667788ull;
    src->Rbx = 0xaabbccddeeff0011ull;
    src->Rsp = 0x4444;
    src->Rip = 0x5555;
    src->Xmm6.Low = 0x667788;
    src->Xmm6.High = 0x112233;
    dst->Rsp = 0x1111;
    dst->Rip = 0x2222;
    dst->Xmm6.Low = 0x3333;
    dst->Xmm6.High = 0x4444;
    if (RtlCopyContext(dst, CONTEXT_INTEGER | CONTEXT_DEBUG_REGISTERS, src) ||
        dst->Rax != src->Rax || dst->Rbx != src->Rbx || dst->Rsp != 0x1111 ||
        dst->Rip != 0x2222 || dst->Xmm6.Low != 0x3333 ||
        dst->ContextFlags != (CONTEXT_CONTROL | CONTEXT_INTEGER)) ExitProcess(5);
    if (RtlCopyExtendedContext(dst_ex, CONTEXT_CONTROL | CONTEXT_FLOATING_POINT, src_ex) ||
        dst->Rsp != src->Rsp || dst->Rip != src->Rip || dst->Xmm6.Low != src->Xmm6.Low ||
        dst->Xmm6.High != src->Xmm6.High || dst->ContextFlags != CONTEXT_FULL) ExitProcess(6);
    if (RtlCopyContext(dst, CONTEXT_XSTATE, src) != STATUS_NOT_SUPPORTED ||
        RtlCopyExtendedContext(dst_ex, CONTEXT_XSTATE, src_ex) != STATUS_NOT_SUPPORTED)
        ExitProcess(7);
    dst->ContextFlags = CONTEXT_i386;
    if (RtlCopyContext(dst, CONTEXT_CONTROL, src) != STATUS_INVALID_PARAMETER) ExitProcess(8);

    // The process advertises no XSAVE area. Configuration explicitly owned
    // by the caller still exercises the real standard and compacted layouts.
    CONTEXT_EX *ex = &test_xstate.context;
    ex->XState.Offset = sizeof(CONTEXT_EX);
    ex->XState.Length = sizeof(test_xstate.header) + sizeof(test_xstate.data);
    if (RtlLocateExtendedFeature(ex, 2, &len)) ExitProcess(9);
    test_xstate.header.Mask = 0x2bull;
    if (RtlGetExtendedFeaturesMask(ex) != 0x28ull) ExitProcess(10);
    RtlSetExtendedFeaturesMask(ex, ~(ULONG64)0);
    if (test_xstate.header.Mask) ExitProcess(11);
    config.EnabledFeatures = 0x0full;
    config.Features[2].Offset = sizeof(XSAVE_FORMAT) + sizeof(XSAVE_AREA_HEADER);
    config.Features[2].Size = 16;
    config.Features[3].Offset = config.Features[2].Offset + 16;
    config.Features[3].Size = 8;
    if (RtlLocateExtendedFeature2(ex, 2, &config, &len) != test_xstate.data || len != 16 ||
        RtlLocateExtendedFeature2(ex, 3, &config, &len) != test_xstate.data + 16 || len != 8 ||
        RtlLocateExtendedFeature2(ex, 64, &config, &len) || len != 8 ||
        RtlLocateExtendedFeature2(ex, 1, &config, &len) || len != 8) ExitProcess(12);
    config.CompactionEnabled = 1;
    config.AlignedFeatures = 1ull << 3;
    test_xstate.header.CompactionMask = (1ull << 63) | 0x0full;
    if (RtlLocateExtendedFeature2(ex, 3, &config, &len) != test_xstate.data + 64 || len != 8)
        ExitProcess(13);
    ex->XState.Length = 128 + 7;
    if (RtlLocateExtendedFeature2(ex, 3, &config, &len) ||
        RtlLocateExtendedFeature2(ex, 2, NULL, &len)) ExitProcess(14);
    ExitProcess(42);
}

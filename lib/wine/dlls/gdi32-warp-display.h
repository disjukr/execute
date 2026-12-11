/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine win32u/d3dkmt.c, restricted to the guest's render-only adapter. */
/* The Windows GDI initialization hook returns void. Compact GDI has
 * no attach routine and initializes its objects on demand. */
void WINAPI GdiDllInitializeWrapper(void) {}

struct warp_memory_info {
    HANDLE process;
    UINT adapter, group;
    UINT64 budget, usage, reservation, available;
    UINT index;
};
_Static_assert(sizeof(struct warp_memory_info)==56,"AMD64 D3DKMT_QUERYVIDEOMEMORYINFO");

static LONG warp_validate_adapter(UINT adapter)
{
    UINT type=0;
    struct { UINT adapter,type; void *data; UINT size; } query={adapter,15,&type,sizeof(type)};
    return adapter && !D3DKMTQueryAdapterInfo(&query) && (type&4) ? 0 : (LONG)0xc000000d;
}

static LONG warp_memory_info(struct warp_memory_info *info)
{
    if (!kmt_accessible(info,sizeof(*info),TRUE) || info->group>1 || info->index ||
        warp_validate_adapter(info->adapter)) return (LONG)0xc000000d;
    if (info->process && info->process!=(HANDLE)(LONG_PTR)-1) return (LONG)0xc00000bb;
    /* Wine leaves all counters at zero when there is no physical Vulkan
     * device. WARP uses guest system memory and has no GPU reservation. */
    info->budget=info->usage=info->reservation=info->available=0;
    return 0;
}

LONG WINAPI D3DKMTQueryVideoMemoryInfo(struct warp_memory_info *info)
{
    DWORD error=GetLastError();
    LONG status=warp_memory_info(info);
    SetLastError(error);
    return status;
}

LONG WINAPI D3DKMTCheckVidPnExclusiveOwnership(const UINT *request)
{
    DWORD error=GetLastError();
    /* Wine reports occlusion only for an exclusively owned source.
     * The software adapter has no display sources or exclusive owners. */
    LONG status=kmt_accessible(request,2*sizeof(UINT),FALSE) ?
        warp_validate_adapter(request[0]) : (LONG)0xc000000d;
    SetLastError(error);
    return status;
}

/* DXGI binds its display, duplication and scheduling table up front.
 * No physical scanout, hardware synchronization or shared GPU resources
 * are available from this adapter. Never claim ownership or signal a wait. */
#define NO_WARP_DISPLAY(name) LONG WINAPI D3DKMT##name(void *request) \
    { return request ? (LONG)0xc00000bb : (LONG)0xc000000d; }
#if __has_include("gdi32-warp-dc.h")
#include "gdi32-warp-dc.h"
#else
NO_WARP_DISPLAY(CreateDCFromMemory)
NO_WARP_DISPLAY(DestroyDCFromMemory)
#endif
NO_WARP_DISPLAY(SetVidPnSourceOwner1)
NO_WARP_DISPLAY(CheckMonitorPowerState)
NO_WARP_DISPLAY(CheckSharedResourceAccess)
NO_WARP_DISPLAY(CreateOutputDupl)
NO_WARP_DISPLAY(DestroyOutputDupl)
NO_WARP_DISPLAY(OutputDuplGetFrameInfo)
NO_WARP_DISPLAY(OutputDuplGetMetaData)
NO_WARP_DISPLAY(OutputDuplGetPointerShapeData)
NO_WARP_DISPLAY(OutputDuplReleaseFrame)
NO_WARP_DISPLAY(WaitForVerticalBlankEvent2)
NO_WARP_DISPLAY(GetDWMVerticalBlankEvent)
NO_WARP_DISPLAY(SetSyncRefreshCountWaitTarget)
NO_WARP_DISPLAY(ChangeVideoMemoryReservation)
#undef NO_WARP_DISPLAY

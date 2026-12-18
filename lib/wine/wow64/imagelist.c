/* Compile Wine's control and IImageList2 implementation in the PE32 caller.
 * Only GDI and window operations cross the WOW64 boundary. */
#define _COMCTL32_
#define COBJMACROS
#define CONST_VTABLE
#define INITGUID
#include <windows.h>
#include <commctrl.h>
#include <commoncontrols.h>
#include <olectl.h>

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define ERR(...) ((void)0)

static void *Alloc(SIZE_T bytes) { return HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,bytes); }
static BOOL Free(void *ptr) { return HeapFree(GetProcessHeap(),0,ptr); }

/* Wine normally catches an access violation in is_valid. Check the page
 * containing the magic field before touching a foreign or retired handle. */
static BOOL readable_magic(const void *address)
{
    MEMORY_BASIC_INFORMATION info;
    if (!VirtualQuery(address,&info,sizeof(info)) || info.State!=MEM_COMMIT ||
        (info.Protect&(PAGE_NOACCESS|PAGE_GUARD))) return FALSE;
    return info.RegionSize>=sizeof(DWORD) &&
        (ULONG_PTR)address-(ULONG_PTR)info.BaseAddress<=info.RegionSize-sizeof(DWORD);
}

#define abs __builtin_abs
#define __WINE_COMCTL32_VERSION 5
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define wcsicmp(a,b) (CompareStringOrdinal(a,-1,b,-1,TRUE)-CSTR_EQUAL)
#include "wine-commctrl.inc"
#undef wcsicmp
#include "wine-imagelist.inc"

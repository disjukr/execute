#define COBJMACROS
#define CONST_VTABLE
#define INITGUID
#define __INLINE_ISEQUAL_GUID
#include <windows.h>
#include <oleauto.h>
#include <uiautomationcore.h>
#include <uiautomationcoreapi.h>
#include <uiautomationclient.h>

static void *host_provider_calloc(SIZE_T count, SIZE_T size)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, count * size);
}

static void host_provider_free(void *value)
{
    HeapFree(GetProcessHeap(), 0, value);
}

#define TRACE(...) ((void)0)
#define calloc host_provider_calloc
#define free host_provider_free
#include "wine-uia-hwnd-host.inc"

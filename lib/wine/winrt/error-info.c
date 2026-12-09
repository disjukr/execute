#define COBJMACROS
#define CONST_VTABLE
#define _OLEAUT32_
#define INITGUID
#include <windows.h>
#include <oleauto.h>
#include <stdint.h>

/* Use the same FLS cleanup path as the rest of the guest runtime. */
static volatile LONG error_slot = FLS_OUT_OF_INDEXES;

static void WINAPI release_error_info(void *value)
{
    IErrorInfo *info = value;
    if (info) IErrorInfo_Release(info);
}

static DWORD get_error_slot(BOOL create)
{
    LONG slot = InterlockedCompareExchange(&error_slot, FLS_OUT_OF_INDEXES, FLS_OUT_OF_INDEXES);
    if ((DWORD)slot == FLS_OUT_OF_INDEXES && create)
    {
        DWORD candidate = FlsAlloc(release_error_info);
        if (candidate == FLS_OUT_OF_INDEXES) return candidate;
        slot = InterlockedCompareExchange(&error_slot, candidate, FLS_OUT_OF_INDEXES);
        if ((DWORD)slot == FLS_OUT_OF_INDEXES) return candidate;
        FlsFree(candidate);
    }
    return slot;
}

static void *error_alloc(SIZE_T size)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size);
}

static void error_free(void *p)
{
    if (p) HeapFree(GetProcessHeap(), 0, p);
}

static WCHAR *error_strdup(const WCHAR *value)
{
    if (!value) return NULL;
    SIZE_T count = 1;
    while (value[count - 1]) ++count;
    WCHAR *copy = error_alloc(count * sizeof(*copy));
    if (copy)
        for (SIZE_T i = 0; i < count; ++i) copy[i] = value[i];
    return copy;
}

/* Wine delay-imports OleAut32. Resolve its allocator when a getter needs it. */
static BSTR error_alloc_bstr(const WCHAR *value)
{
    if (!value) return NULL;
    HMODULE oleaut = GetModuleHandleW(L"oleaut32.dll");
    if (!oleaut) oleaut = LoadLibraryW(L"oleaut32.dll");
    if (!oleaut) return NULL;
    BSTR (WINAPI *alloc)(LPCOLESTR) = (void *)GetProcAddress(oleaut, "SysAllocString");
    return alloc ? alloc(value) : NULL;
}

static BOOL equal_iid(REFIID left, REFIID right)
{
    const BYTE *a = (const BYTE *)left, *b = (const BYTE *)right;
    for (SIZE_T i = 0; i < sizeof(IID); ++i)
        if (a[i] != b[i]) return FALSE;
    return TRUE;
}

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define malloc error_alloc
#define free error_free
#define wcsdup error_strdup
#define SysAllocString error_alloc_bstr
#undef IsEqualIID
#define IsEqualIID equal_iid
#include "wine-errorinfo.inc"

HRESULT WINAPI GetErrorInfo(ULONG reserved, IErrorInfo **info)
{
    if (reserved || !info) return E_INVALIDARG;
    *info = NULL;
    DWORD slot = get_error_slot(FALSE);
    if (slot == FLS_OUT_OF_INDEXES) return S_FALSE;
    IErrorInfo *value = FlsGetValue(slot);
    if (!value) return S_FALSE;
    if (!FlsSetValue(slot, NULL)) return E_OUTOFMEMORY;
    *info = value;
    return S_OK;
}

HRESULT WINAPI SetErrorInfo(ULONG reserved, IErrorInfo *info)
{
    if (reserved) return E_INVALIDARG;
    DWORD slot = get_error_slot(info != NULL);
    if (slot == FLS_OUT_OF_INDEXES) return info ? E_OUTOFMEMORY : S_OK;
    IErrorInfo *prev = FlsGetValue(slot);
    if (info) IErrorInfo_AddRef(info);
    if (!FlsSetValue(slot, info))
    {
        release_error_info(info);
        return E_OUTOFMEMORY;
    }
    release_error_info(prev);
    return S_OK;
}

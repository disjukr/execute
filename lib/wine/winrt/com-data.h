/* SPDX-License-Identifier: LGPL-2.1-or-later */
static void *string_alloc(SIZE_T len) { return HeapAlloc(GetProcessHeap(),0,len); }
static void string_free(void *p) { HeapFree(GetProcessHeap(),0,p); }
static void *string_copy(void *dst,const void *src,SIZE_T bytes)
{
#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
    if (bytes>=256 && bulk_memory(BULK_MOVE,dst,(uintptr_t)src,bytes)) return dst;
#endif
    for (SIZE_T i=0;i<bytes;++i) ((BYTE *)dst)[i]=((const BYTE *)src)[i];
    return dst;
}
static const WCHAR *string_find_unit(const WCHAR *text,WCHAR ch,SIZE_T count)
{
#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
    if (count>=128) {
        unsigned r=bulk_memory(BULK_FIND_WORD,text,ch,count);
        if (r) return r>count ? NULL : text+(r-1);
    }
#endif
    for (SIZE_T i=0;i<count;++i) if (text[i]==ch) return text+i;
    return NULL;
}
#define TRACE(...) ((void)0)
#define malloc string_alloc
#define free string_free
#define memcpy string_copy
#define wmemchr string_find_unit
#include "wine-winstring.inc"
#undef wmemchr
#undef memcpy
#undef free
#undef malloc
#undef TRACE

#include "guid-text.h"

/* OleAut uses COM task memory itself. Resolve its ownership operations on
 * demand so the COMBASE loader has no eager dependency cycle. */
static FARPROC oleaut_lifetime_proc(const char *name)
{
    HMODULE oleaut = GetModuleHandleW(L"oleaut32.dll");
    if (!oleaut) oleaut = LoadLibraryW(L"oleaut32.dll");
    return oleaut ? GetProcAddress(oleaut, name) : NULL;
}

static void variant_free_string(BSTR string)
{
    if (!string) return;
    void (WINAPI *destroy)(BSTR) = (void *)oleaut_lifetime_proc("SysFreeString");
    if (destroy) destroy(string);
}

static HRESULT variant_destroy_safearray(SAFEARRAY *array)
{
    HRESULT (WINAPI *destroy)(SAFEARRAY *) = (void *)oleaut_lifetime_proc("SafeArrayDestroy");
    return destroy ? destroy(array) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
}

static BSTR variant_alloc_string(const OLECHAR *str)
{
    BSTR (WINAPI *alloc)(const OLECHAR *) = (void *)oleaut_lifetime_proc("SysAllocString");
    return alloc ? alloc(str) : NULL;
}

static HRESULT variant_copy_array(SAFEARRAY *array, SAFEARRAY **out)
{
    HRESULT (WINAPI *copy)(SAFEARRAY *, SAFEARRAY **) = (void *)oleaut_lifetime_proc("SafeArrayCopy");
    return copy ? copy(array,out) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
}

static void *variant_zero(void *dst, int value, SIZE_T count)
{
    for (SIZE_T i = 0; i < count; i++) ((BYTE *)dst)[i] = value;
    return dst;
}

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define SysFreeString variant_free_string
#define SafeArrayDestroy variant_destroy_safearray
#define memset variant_zero
static SIZE_T variant_len_a(const char *s) { SIZE_T n=0; while (s[n]) ++n; return n; }
static SIZE_T variant_len_w(const WCHAR *s) { SIZE_T n=0; while (s[n]) ++n; return n; }
#define lstrlenA variant_len_a
#define lstrlenW variant_len_w
#define CHARS_IN_GUID GUID_TEXT_UNITS
#include "wine-iid.inc"
#undef CHARS_IN_GUID
#define FIXME(...) ((void)0)
#define SysAllocString variant_alloc_string
#define SafeArrayCopy variant_copy_array
#define strlen lstrlenA
#define memcpy string_copy
#include "wine-propvariant-clear.inc"
#undef memcpy
#undef strlen
#undef lstrlenW
#undef lstrlenA
#undef SafeArrayCopy
#undef SysAllocString
#undef FIXME
#undef memset
#undef SafeArrayDestroy
#undef SysFreeString
#undef WARN
#undef TRACE

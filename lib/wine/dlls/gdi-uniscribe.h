/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Common adapter for Wine gdi32/uniscribe. Use the guest's GDI objects
 * for tables and outlines, and its own locale and registry providers. */
#include <usp10.h>
static DWORD script_color(int index)
{
    HMODULE module=GetModuleHandleW(L"user32.dll");
    DWORD (WINAPI *color)(int)=module ? (void *)GetProcAddress(module,"GetSysColor") : NULL;
    return color ? color(index) : 0;
}
static LCID script_locale(LCID locale)
{
    if (locale==LOCALE_SYSTEM_DEFAULT) return GetSystemDefaultLCID();
    if (locale==LOCALE_USER_DEFAULT || locale==LOCALE_NEUTRAL) return GetUserDefaultLCID();
    return locale;
}
static BOOL script_fallback(DWORD tag,WCHAR *name)
{
    static const WCHAR key[]=L"Software\\Wine\\Uniscribe\\Fallback";
    WCHAR digits[9];
    UINT i=8;
    digits[8]=0;
    do { digits[--i]=L"0123456789abcdef"[tag&15]; tag>>=4; } while (tag);
    HMODULE module=GetModuleHandleW(L"kernelbase.dll");
    LSTATUS (WINAPI *get)(HKEY,LPCWSTR,LPCWSTR,DWORD,DWORD *,PVOID,DWORD *)=module ?
        (void *)GetProcAddress(module,"RegGetValueW") : NULL;
    DWORD size=LF_FACESIZE*sizeof(WCHAR);
    return get && !get(HKEY_CURRENT_USER,key,digits+i,RRF_RT_REG_SZ,NULL,name,&size) &&
        size>=sizeof(WCHAR) && size<=LF_FACESIZE*sizeof(WCHAR) && !name[size/sizeof(WCHAR)-1];
}

#define NtGdiGetGlyphIndicesW GetGlyphIndicesW
#define NtGdiGetFontData GetFontData
#define NtGdiGetTextCharsetInfo GetTextCharsetInfo
#define NtUserGetSysColor script_color
#define ConvertDefaultLocale script_locale
#define RtlUshortByteSwap __builtin_bswap16
#define RtlUlongByteSwap __builtin_bswap32
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
#define FIXME(...)
#define qsort script_qsort
#define qsort_s script_qsort_s
#define bsearch script_bsearch
#define bsearch_s script_bsearch_s
#define realloc(p,n) ((p) ? HeapReAlloc(GetProcessHeap(),0,p,n) : malloc(n))
#define memset gdi_memset
#define memcmp script_memcmp
#define memmove script_memmove
#define memcpy region_memcpy
#define wcschr script_wcschr
#define fabs __builtin_fabs
#define abs __builtin_abs
#include "wine-gdi-scripts.inc"
#undef abs
#undef fabs
#undef wcschr
#undef memcpy
#undef memmove
#undef memcmp
#undef memset
#undef realloc
#undef qsort_s
#undef qsort
#undef bsearch_s
#undef bsearch
#undef FIXME
#undef ARRAY_SIZE
#undef MS_MAKE_TAG

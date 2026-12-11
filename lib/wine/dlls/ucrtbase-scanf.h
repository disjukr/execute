/* SPDX-License-Identifier: LGPL-2.1-or-later */
typedef struct
{
    ULONG SizeOfBitMap;
    ULONG *Buffer;
} RTL_BITMAP;

__declspec(dllimport) void WINAPI RtlInitializeBitMap(RTL_BITMAP *,ULONG *,ULONG);
__declspec(dllimport) void WINAPI RtlSetBits(RTL_BITMAP *,ULONG,ULONG);
__declspec(dllimport) BOOLEAN WINAPI RtlAreBitsSet(const RTL_BITMAP *,ULONG,ULONG);
__declspec(dllimport) BOOLEAN WINAPI RtlAreBitsClear(const RTL_BITMAP *,ULONG,ULONG);
int CDECL wctomb(char *,wchar_t);

static BOOL scan_store_narrow(char *output,wchar_t ch,BOOL wide_input)
{
    if (wide_input) return wctomb(output,ch)==1;
    *output=(char)ch;
    return TRUE;
}

static BOOL scan_store(void *output,size_t offset,BOOL wide,wchar_t ch,BOOL wide_input)
{
    if (!wide) return scan_store_narrow((char *)output+offset,ch,wide_input);
    ((wchar_t *)output)[offset]=ch;
    return TRUE;
}

#include "wine-ucrt-scanf-digits.inc"
#define EOF (-1)
#define STRING
#include "wine-ucrt-scanf.inc"
#define SECURE
#include "wine-ucrt-scanf.inc"
#undef SECURE
#define WIDE_SCANF
#include "wine-ucrt-scanf.inc"
#define SECURE
#include "wine-ucrt-scanf.inc"
#undef WIDE_SCANF
#undef SECURE
#undef STRING
#undef EOF

/* Wine's NUL-terminated scanner shares one floating-point pushback path.
 * Give it a terminated view of an input supplied with an explicit length. */
static const void *scan_input(const void *input,size_t limit,size_t unit,void **owned)
{
    if (limit==SIZE_MAX) return input;
    size_t used=0;
    while (used<limit && (unit==sizeof(WCHAR) ? ((const WCHAR *)input)[used] : ((const char *)input)[used]))
        ++used;
    if (used<limit) return input;
    if (used>=SIZE_MAX/unit) return NULL;
    *owned=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,(used+1)*unit);
    if (*owned) memcpy(*owned,input,used*unit);
    return *owned;
}

int CDECL __stdio_common_vswscanf(UINT64 options,const WCHAR *input,size_t length,
                                const WCHAR *format,execute_crt_locale locale,va_list args)
{
    if (!MSVCRT_CHECK_PMT(input && format)) return -1;
    void *owned=NULL;
    input=scan_input(input,length,sizeof(WCHAR),&owned);
    if (!input) { *_errno()=ENOMEM; return -1; }
    BOOL legacy_wide=!!(options&_CRT_INTERNAL_SCANF_LEGACY_WIDE_SPECIFIERS);
    int result=options&_CRT_INTERNAL_SCANF_SECURECRT ? vswscanf_s_l(input,format,locale,legacy_wide,args) :
        vswscanf_l(input,format,locale,legacy_wide,args);
    if (owned) HeapFree(GetProcessHeap(),0,owned);
    return result;
}

int CDECL __stdio_common_vsscanf(UINT64 options,const char *input,size_t length,
                               const char *format,execute_crt_locale locale,va_list args)
{
    if (!MSVCRT_CHECK_PMT(input && format)) return -1;
    void *owned=NULL;
    input=scan_input(input,length,sizeof(char),&owned);
    if (!input) { *_errno()=ENOMEM; return -1; }
    int result=options&_CRT_INTERNAL_SCANF_SECURECRT ? vsscanf_s_l(input,format,locale,args) :
        vsscanf_l(input,format,locale,args);
    if (owned) HeapFree(GetProcessHeap(),0,owned);
    return result;
}

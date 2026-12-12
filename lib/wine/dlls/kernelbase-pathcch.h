/* Lexical PathCch subset from the pinned Wine kernelbase/path.c.
 * These helpers never forward to the browser or host filesystem. */
#undef WINPATHCCHAPI
#define WINPATHCCHAPI
#define PATHCCH_NO_DEPRECATE
#include <pathcch.h>

#define STRSAFE_E_INSUFFICIENT_BUFFER ((HRESULT)0x8007007a)
static WCHAR path_ascii_fold(WCHAR c)
{
    return c>='A' && c<='Z' ? c+('a'-'A') : c;
}
static int path_ascii_compare(const WCHAR *a,const WCHAR *b,SIZE_T count)
{
    for (SIZE_T i=0;i<count;i++) {
        WCHAR ac=path_ascii_fold(a[i]), bc=path_ascii_fold(b[i]);
        if (ac!=bc) return (int)ac-(int)bc;
        if (!ac) break;
    }
    return 0;
}
static BOOL path_isalpha(int value)
{
    return (value>='A' && value<='Z') || (value>='a' && value<='z');
}
static BOOL path_isxdigit(int value)
{
    return (value>='0' && value<='9') || (value>='A' && value<='F') || (value>='a' && value<='f');
}
static SIZE_T path_unbounded_length(const WCHAR *path)
{
    return path ? wide_length(path) : 0; /* lstrlenW(NULL) is zero. */
}
static WCHAR *path_copy(WCHAR *destination,const WCHAR *source)
{
    WCHAR *result=destination;
    while ((*destination++=*source++)) {}
    return result;
}
static WCHAR *path_cat(WCHAR *destination,const WCHAR *source)
{
    path_copy(destination+wide_length(destination),source);
    return destination;
}
static void path_copy_bounded(WCHAR *destination,const WCHAR *source,SIZE_T capacity)
{
    SIZE_T length=0;
    while (length+1<capacity && source[length]) {
        destination[length]=source[length];
        ++length;
    }
    destination[length]=0;
}
static void *path_move(void *destination,const void *source,SIZE_T bytes)
{
    BYTE *dst=destination;
    const BYTE *src=source;
    if ((UINT_PTR)dst<(UINT_PTR)src) {
        for (SIZE_T i=0;i<bytes;i++) dst[i]=src[i];
    } else if (dst!=src) {
        while (bytes) { --bytes; dst[bytes]=src[bytes]; }
    }
    return destination;
}
static WCHAR *path_find_char(const WCHAR *path,WCHAR value)
{
    while (*path && *path!=value) ++path;
    return *path==value ? (WCHAR *)path : NULL;
}
static SIZE_T path_bounded_length(const WCHAR *path,SIZE_T capacity)
{
    SIZE_T n=0;
    while (n<capacity && path[n]) ++n;
    return n;
}
static BOOL terminated_path(const WCHAR *path,SIZE_T capacity)
{
    return path && path_bounded_length(path,capacity)<capacity;
}

/* Put guards around counted public buffers before Wine's unbounded string
 * helpers. Internal Wine calls already own a terminated temporary path. */
HRESULT WINAPI wine_add_backslash_ex(WCHAR *,SIZE_T,WCHAR **,SIZE_T *);
HRESULT WINAPI wine_append_ex(WCHAR *,SIZE_T,const WCHAR *,DWORD);
static HRESULT WINAPI wine_remove_backslash_ex(WCHAR *,SIZE_T,WCHAR **,SIZE_T *);
HRESULT WINAPI wine_canonicalize(WCHAR *,SIZE_T,const WCHAR *);
HRESULT WINAPI wine_canonicalize_ex(WCHAR *,SIZE_T,const WCHAR *,DWORD);
HRESULT WINAPI wine_strip_prefix(WCHAR *,SIZE_T);
HRESULT WINAPI wine_strip_to_root(WCHAR *,SIZE_T);
BOOL WINAPI wine_is_unc_ex(const WCHAR *,const WCHAR **);
NTSYSAPI WCHAR WINAPI RtlUpcaseUnicodeChar(WCHAR);
#define PathCchAddBackslashEx wine_add_backslash_ex
#define PathCchFindExtension wine_find_extension
#define PathCchAppendEx wine_append_ex
#define PathCchRemoveBackslashEx wine_remove_backslash_ex
#define PathCchCanonicalize wine_canonicalize
#define PathCchCanonicalizeEx wine_canonicalize_ex
#define PathCchStripPrefix wine_strip_prefix
#define PathCchStripToRoot wine_strip_to_root
#define PathIsUNCEx wine_is_unc_ex
#define isalpha path_isalpha
#define isxdigit path_isxdigit
#define wcsnicmp path_ascii_compare
#define lstrlenW path_unbounded_length
#define lstrcpyW path_copy
#define lstrcpynW path_copy_bounded
#define lstrcatW path_cat
#define towupper RtlUpcaseUnicodeChar
#define memcpy path_move
#define memmove path_move
#define StrRChrW path_find_last_char
#define StrChrW path_find_char_api
#define wcsnlen path_bounded_length
#define wcschr path_find_char
#include "wine-pathcch.inc"
#undef wcschr
#undef wcsnlen
#undef StrChrW
#undef StrRChrW
#undef memmove
#undef memcpy
#undef towupper
#undef lstrcatW
#undef lstrcpynW
#undef lstrcpyW
#undef lstrlenW
#undef wcsnicmp
#undef isxdigit
#undef isalpha
#undef PathIsUNCEx
#undef PathCchStripToRoot
#undef PathCchStripPrefix
#undef PathCchCanonicalizeEx
#undef PathCchCanonicalize
#undef PathCchRemoveBackslashEx
#undef PathCchAppendEx
#undef PathCchFindExtension
#undef PathCchAddBackslashEx

HRESULT WINAPI PathCchFindExtension(const WCHAR *path,SIZE_T capacity,const WCHAR **extension)
{
    if (!extension) return E_INVALIDARG;
    return wine_find_extension(path,capacity,extension);
}

HRESULT WINAPI PathCchAddBackslashEx(WCHAR *path,SIZE_T capacity,WCHAR **end,SIZE_T *remaining)
{
    if (!terminated_path(path,capacity)) {
        if (end) *end=NULL;
        if (remaining) *remaining=0;
        return STRSAFE_E_INSUFFICIENT_BUFFER;
    }
    return wine_add_backslash_ex(path,capacity,end,remaining);
}
HRESULT WINAPI PathCchAddBackslash(WCHAR *path,SIZE_T capacity)
{
    return PathCchAddBackslashEx(path,capacity,NULL,NULL);
}
HRESULT WINAPI PathCchAppendEx(WCHAR *path,SIZE_T capacity,const WCHAR *suffix,DWORD flags)
{
    if (capacity>PATHCCH_MAX_CCH || !terminated_path(path,capacity)) return E_INVALIDARG;
    return wine_append_ex(path,capacity,suffix,flags);
}
HRESULT WINAPI PathCchAppend(WCHAR *path,SIZE_T capacity,const WCHAR *suffix)
{
    return PathCchAppendEx(path,capacity,suffix,PATHCCH_NONE);
}
HRESULT WINAPI PathCchRemoveBackslash(WCHAR *path,SIZE_T capacity)
{
    WCHAR *end;
    SIZE_T remaining;
    if (!path) return E_INVALIDARG;
    return wine_remove_backslash_ex(path,capacity,&end,&remaining);
}
HRESULT WINAPI PathCchCanonicalize(WCHAR *out,SIZE_T size,const WCHAR *in)
{
    return out && in ? wine_canonicalize(out,size,in) : E_INVALIDARG;
}
HRESULT WINAPI PathCchCanonicalizeEx(WCHAR *out,SIZE_T size,const WCHAR *in,DWORD flags)
{
    return out && in ? wine_canonicalize_ex(out,size,in,flags) : E_INVALIDARG;
}
HRESULT WINAPI PathCchStripPrefix(WCHAR *path,SIZE_T size)
{
    if (size>PATHCCH_MAX_CCH || !terminated_path(path,size)) return E_INVALIDARG;
    return wine_strip_prefix(path,size);
}
HRESULT WINAPI PathCchStripToRoot(WCHAR *path,SIZE_T size)
{
    if (size>PATHCCH_MAX_CCH || !terminated_path(path,size)) return E_INVALIDARG;
    return wine_strip_to_root(path,size);
}
BOOL WINAPI PathIsUNCEx(const WCHAR *path,const WCHAR **server)
{
    if (!path) {
        if (server) *server=NULL;
        return FALSE;
    }
    return wine_is_unc_ex(path,server);
}

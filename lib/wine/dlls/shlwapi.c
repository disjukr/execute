/* Path and URL operations from Wine KernelBase.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define CONST_VTABLE
#define _SHLWAPI_
#define _CRTBLD
#include <windows.h>
#include <initguid.h>
#include <objbase.h>
#include <shlguid.h>
#define StrChrNW sdk_StrChrNW
#define StrStrNIW sdk_StrStrNIW
#define StrCmpNCW sdk_StrCmpNCW
#define StrCmpNICW sdk_StrCmpNICW
#define StrCmpICW sdk_StrCmpICW
#define SHAnsiToUnicode sdk_SHAnsiToUnicode
#define SHUnicodeToAnsi sdk_SHUnicodeToAnsi
#define StrFormatByteSizeEx sdk_StrFormatByteSizeEx
#include <shlwapi.h>
#undef StrFormatByteSizeEx
#undef SHUnicodeToAnsi
#undef SHAnsiToUnicode
#undef StrChrNW
#undef StrStrNIW
#undef StrCmpNCW
#undef StrCmpNICW
#undef StrCmpICW
#include <intshcut.h>
#include <wininet.h>
#include <stdbool.h>
#include <string.h>
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define ARRAY_SIZE(value) (sizeof(value) / sizeof((value)[0]))
#define lstrlenW wcslen
#define lstrcpyW wcscpy
#define lstrcatW wcscat
#define wcsnicmp _wcsnicmp
#define StrToInt64ExW wine_StrToInt64ExW
#define StrToIntExW wine_StrToIntExW

static const char hexDigits[] = "0123456789ABCDEF";

/* URL syntax and DOS drive letters use ASCII character classes. */
static int ascii_alpha(unsigned int ch)
{
    return ((ch | 0x20) - 'a') <= 'z' - 'a';
}

static int ascii_hex(unsigned int ch)
{
    return ch - '0' <= 9 || ((ch | 0x20) - 'a') <= 'f' - 'a';
}

static int url_alnum(WCHAR ch)
{
    WORD type;
    return GetStringTypeW(CT_CTYPE1, &ch, 1, &type) &&
           (type & (C1_ALPHA | C1_DIGIT));
}

#define isalpha ascii_alpha
#define isxdigit ascii_hex
#undef iswalnum
#define iswalnum url_alnum
#include "wine-shlwapi-url-data.inc"
/* The guest has one locale per process. Use the same NT Unicode
 * upcase table as the guest filesystem and registry. */
NTSYSAPI WCHAR WINAPI RtlUpcaseUnicodeChar(WCHAR);
#define towupper RtlUpcaseUnicodeChar
#define GetThreadLocale GetUserDefaultLCID
/* Track runs of path separators while advancing by whole ANSI characters.
 * A byte 0x5c at the end of a DBCS character is part of the file name. */
static char *path_last_separator(char *path)
{
    char *prev=NULL,*last=NULL;
    while (*path) {
        if (*path=='\\') last=prev && *prev=='\\' ? prev : path;
        prev=path;
        path=CharNextA(path);
    }
    return last;
}

#include "wine-functions.inc"
#define ERR(...) ((void)0)
#include "wine-shell-key.inc"
#undef ERR
HKEY WINAPI SHGetShellKey(DWORD flags, LPCWSTR key, BOOL create)
{
    return SHGetShellKeyEx(flags,key,create,MAXIMUM_ALLOWED);
}
#include "wine-shlwapi-policy.inc"
#undef GetThreadLocale
#undef towupper

NTSYSAPI WCHAR WINAPI RtlDowncaseUnicodeChar(WCHAR ch);

static int ascii_tolower(int ch)
{
    return ascii_alpha(ch) ? ch | 0x20 : ch;
}

static const WCHAR *url_find_char(const WCHAR *str, WCHAR ch, size_t count)
{
    while (count--) if (*str++ == ch) return str - 1;
    return NULL;
}

#undef tolower
#define tolower ascii_tolower
#define wmemchr url_find_char
#include "wine-shlwapi-url-combine.inc"

#include "wine-shlwapi-network-path.inc"
#include "shlwapi-assoc.h"

/* IDS_BYTES_FORMAT from Wine's shlwapi.rc and the guest UI translations. */
static LPCWSTR byte_format(void)
{
    switch (GetUserDefaultUILanguage()) {
    case 0x0412: return L"%d 바이트";
    case 0x0411: return L"%d バイト";
    case 0x0804: return L"%d 字节";
    case 0x0404: return L"%d 位元組";
    default: return L"%d bytes";
    }
}

/* The non-negative scaled byte counts fit in an integer. */
#define floor(value) ((LONGLONG)(value))
#define round(value) ((LONGLONG)((value)+0.5))
#include "wine-shlwapi-byte-size.inc"
#undef floor
#undef round

#ifndef EXECUTE_OLEAUT32_PORT_H
#define EXECUTE_OLEAUT32_PORT_H

#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define _OLEAUT32_
/* Keep the pinned Automation prototypes (including const inputs). */
#define _OLEAUTO_H_
#include <windows.h>
#define __WINE_DEALLOC(fn)
#define __WINE_MALLOC
#include "wine-oleauto.h"

#include <stdint.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>
BOOL automation_ctype(WCHAR ch, WORD mask);
LCID automation_convert_locale(LCID lcid);
int automation_wcsnicmp(const WCHAR *left, const WCHAR *right, SIZE_T count);
int automation_swprintf(WCHAR *buffer, SIZE_T count, const WCHAR *format, ...);
int WINAPI automation_number_format(LCID, DWORD, const WCHAR *, const NUMBERFMTW *, WCHAR *, int);
int WINAPI automation_currency_format(LCID, DWORD, const WCHAR *, const CURRENCYFMTW *, WCHAR *, int);
#undef iswspace
#undef iswdigit
#undef iswalpha
#define iswspace(ch) automation_ctype((ch), C1_SPACE)
#define iswdigit(ch) automation_ctype((ch), C1_DIGIT)
#define iswalpha(ch) automation_ctype((ch), C1_ALPHA)
#define ConvertDefaultLocale automation_convert_locale
#define wcsicmp(left, right) automation_wcsnicmp((left), (right), (SIZE_T)-1)
#define wcsnicmp automation_wcsnicmp
#define lstrlenW wcslen
#define GetNumberFormatW automation_number_format
#define GetCurrencyFormatW automation_currency_format

#define DECLSPEC_EXPORT __declspec(dllexport)
#define WINE_NO_DEBUG_MSGS
#define WINE_NO_TRACE_MSGS
#define __WINESRC__
#include "wine/debug.h"
#undef __WINE_GET_DEBUGGING_ERR
#define __WINE_GET_DEBUGGING_ERR(channel) 0

/* Private flags from Wine's oaidl.idl. */
#define FADF_DATADELETED 0x1000
#define FADF_CREATEVECTOR 0x2000
#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))

#ifndef DECLSPEC_HOTPATCH
#define DECLSPEC_HOTPATCH
#endif

#endif

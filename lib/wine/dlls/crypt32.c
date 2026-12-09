/* Wine crypt32/base64.c and its string dependencies. SPDX-License-Identifier: LGPL-2.1-or-later */
#define _CRYPT32_
#include <windows.h>
#include <wincrypt.h>
__declspec(dllimport) WCHAR WINAPI RtlDowncaseUnicodeChar(WCHAR);
#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#define towlower RtlDowncaseUnicodeChar
#define lstrlenW(s) ((int)wcslen(s))
#define lstrcpyW wcscpy
#include "wine-functions.inc"
#include "wine-base64.inc"

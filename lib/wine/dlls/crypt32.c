/* Wine crypt32 base64, certificate decoding and in-memory stores. SPDX-License-Identifier: LGPL-2.1-or-later */
#define WINIMPM
#include <stdint.h>
#include <stddef.h>
#include <windows.h>
#include <wincrypt.h>
#include <wintrust.h>
__declspec(dllimport) WCHAR WINAPI RtlDowncaseUnicodeChar(WCHAR);
#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#define towlower RtlDowncaseUnicodeChar
#define lstrlenW(s) ((int)wcslen(s))
#define lstrcpyW wcscpy
#include "wine-functions.inc"
#include "wine-base64.inc"
#include "crypt32-decode.h"
#include "crypt32-store.h"
#include "crypt32-query.h"

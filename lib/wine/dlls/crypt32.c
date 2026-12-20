/* Wine crypt32 base64, certificate decoding and in-memory stores. SPDX-License-Identifier: LGPL-2.1-or-later */
#define WINIMPM
#define DPAPI_IMP
#include <stdint.h>
#include <stddef.h>
#define WIN32_NO_STATUS
#include <windows.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <wintrust.h>
__declspec(dllimport) WCHAR WINAPI RtlDowncaseUnicodeChar(WCHAR);
#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#define towlower RtlDowncaseUnicodeChar
#define lstrlenW(s) ((int)wcslen(s))
#define lstrcpyW wcscpy
#include "wine-crypt32.inc"
#include "wine-base64.inc"
#include "crypt32-decode.h"
#include "crypt32-name.h"
#include "crypt32-usage.h"
#include "crypt32-store.h"
#include "crypt32-property.h"
#include "crypt32-query.h"
#include "crypt32-protect.h"

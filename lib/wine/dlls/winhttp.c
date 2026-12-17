/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Read the guest's per-user connection settings. Network I/O has no transport. */
#define _WINHTTP_INTERNAL_
#include <windows.h>
#include <winhttp.h>

#define TRACE(...) ((void)0)
#define memset __builtin_memset
#define malloc(size) HeapAlloc(GetProcessHeap(),0,size)
#define free(p) do { if (p) HeapFree(GetProcessHeap(),0,p); } while (0)
#include "wine-proxy.inc"

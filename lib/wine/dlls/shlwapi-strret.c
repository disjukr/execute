/* Wine shlwapi/string.c, using the same task allocator as shell32.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#define _SHLWAPI_
#include <windows.h>
#include <objbase.h>
#include <shtypes.h>
#include <shlwapi.h>
#include <string.h>
#include "shell-task-memory.h"
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define CoTaskMemAlloc shell_item_task_alloc
#define CoTaskMemFree shell_item_task_free
#ifndef _WIN64
/* PE32 SHLWAPI is built before the guest CRT. */
#undef RtlMoveMemory
__declspec(dllimport) void WINAPI RtlMoveMemory(void *,const void *,SIZE_T);
#define memcpy RtlMoveMemory
#endif
#include "wine-shlwapi-strret.inc"

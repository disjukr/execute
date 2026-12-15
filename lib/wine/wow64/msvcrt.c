/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#define _CRTBLD
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include "../dlls/ucrtbase-heap.h"

#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#define DECLSPEC_HOTPATCH
#define _MSVCR_VER 0
typedef void (CDECL *_INITTERMFUN)(void);
typedef int (CDECL *MSVCRT_new_handler_func)(size_t);
static MSVCRT_new_handler_func MSVCRT_new_handler;
static LONG MSVCRT_new_mode;
static CRITICAL_SECTION heap_lock;
#define LOCK_HEAP EnterCriticalSection(&heap_lock)
#define UNLOCK_HEAP LeaveCriticalSection(&heap_lock)
#define MSVCRT_CHECK_PMT(expr) ((expr) || (*_errno()=EINVAL,0))
int MSVCRT__adjust_fdiv;

static DWORD error_slot=TLS_OUT_OF_INDEXES;
static int fallback_error;
int *CDECL _errno(void)
{
    DWORD saved=GetLastError();
    int *value=TlsGetValue(error_slot);
    if (!value) {
        value=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*value));
        if (value && !TlsSetValue(error_slot,value)) {
            HeapFree(GetProcessHeap(),0,value);
            value=NULL;
        }
    }
    SetLastError(saved);
    return value ? value : &fallback_error;
}
BOOL WINAPI DllMain(HINSTANCE image,DWORD reason,void *reserved)
{
    if (reason==DLL_PROCESS_ATTACH) {
        error_slot=TlsAlloc();
        if (error_slot==TLS_OUT_OF_INDEXES) return FALSE;
        InitializeCriticalSection(&heap_lock);
    } else if ((reason==DLL_THREAD_DETACH || reason==DLL_PROCESS_DETACH) &&
               error_slot!=TLS_OUT_OF_INDEXES) {
        void *value=TlsGetValue(error_slot);
        if (value) HeapFree(GetProcessHeap(),0,value);
        if (reason==DLL_PROCESS_DETACH) {
            DeleteCriticalSection(&heap_lock);
            TlsFree(error_slot);
        }
    }
    return TRUE;
}
#include "wine-msvcrt32.inc"

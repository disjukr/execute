/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#define _CRTBLD
#define _SECIMP
/* On i386 the native RtlUnwind returns to _global_unwind2. */
#define RtlUnwind RtlUnwind_noreturn
#include <windows.h>
#undef RtlUnwind
__declspec(dllimport) void WINAPI RtlUnwind(void *,void *,EXCEPTION_RECORD *,void *);
#include <stdint.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <float.h>
#include <limits.h>
#define WARN(...) ((void)0)
#define ERR(...) ((void)0)
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
typedef long __msvcrt_long;
typedef unsigned long __msvcrt_ulong;
typedef struct { char *name; char mangled[1]; } type_info140;
#include "../dlls/ucrtbase-heap.h"
#include "../dlls/crt-multibyte-state.h"
#include "../dlls/ucrtbase-math.h"

#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#define DECLSPEC_HOTPATCH
#define _MSVCR_VER 0
typedef void (CDECL *_INITTERMFUN)(void);
typedef int (CDECL *_INITTERM_E_FN)(void);
typedef int (CDECL *MSVCRT_new_handler_func)(size_t);
static MSVCRT_new_handler_func MSVCRT_new_handler;
static LONG MSVCRT_new_mode;
#include "wine-msvcrt32-lock.inc"
typedef void (CDECL *_PVFV)(void);
typedef struct { _PVFV *_first,*_last,*_end; } _onexit_table_t;
typedef void (WINAPI *_tls_callback_type)(void *,ULONG,void *);
static _onexit_table_t MSVCRT_atexit_table;
static _tls_callback_type tls_atexit_callback;
static CRITICAL_SECTION MSVCRT_onexit_cs={.LockCount=-1};
#define LOCK_EXIT _lock(_EXIT_LOCK1)
#define UNLOCK_EXIT _unlock(_EXIT_LOCK1)
#define LOCK_HEAP _lock(_HEAP_LOCK)
#define UNLOCK_HEAP _unlock(_HEAP_LOCK)
#define MSVCRT_CHECK_PMT(expr) ((expr) || (*_errno()=EINVAL,0))
int MSVCRT__adjust_fdiv;
static _purecall_handler purecall_handler;
static void CDECL fatal_runtime_error(int code)
{
    char error[]="\nruntime error R6000\n";
    DWORD written;
    error[18]='0'+code/10;
    error[19]='0'+code%10;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE),error,sizeof(error)-1,&written,NULL);
    ExitProcess(255);
}
#define _amsg_exit fatal_runtime_error

static BOOL sse2_supported;
static DWORD data_slot=TLS_OUT_OF_INDEXES;
typedef struct {
    int thread_errno;
    _invalid_parameter_handler invalid_parameter_handler;
    unsigned int random_seed,locale_flags;
    BOOL utf8_locale;
    crt_mbstate mbrtowc_state, mbrlen_state, mbsrtowcs_state;
} thread_data_t;
static thread_data_t fallback_data={.random_seed=1};
static thread_data_t *msvcrt_get_thread_data(void)
{
    DWORD saved=GetLastError();
    thread_data_t *value=TlsGetValue(data_slot);
    if (!value) {
        value=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*value));
        if (value) value->random_seed=1;
        if (value && !TlsSetValue(data_slot,value)) {
            HeapFree(GetProcessHeap(),0,value);
            value=NULL;
        }
    }
    SetLastError(saved);
    return value ? value : &fallback_data;
}
int *CDECL _errno(void) { return &msvcrt_get_thread_data()->thread_errno; }
#include "../dlls/ucrtbase-locale.h"
/* Without _putenv the CRT's environment is an immutable snapshot. Keep
 * getenv results stable across calls and release both arrays on detach. */
static char **MSVCRT__environ;
static char *environment;
static INIT_ONCE env_once=INIT_ONCE_STATIC_INIT;
static BOOL WINAPI init_environ(INIT_ONCE *once,void *arg,void **ctx)
{
    char *block=GetEnvironmentStringsA();
    if (!block) return FALSE;
    size_t count=0;
    for (char *p=block;*p;p+=strlen(p)+1) if (*p!='=') ++count;
    char **entries=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,(count+1)*sizeof(*entries));
    if (!entries) {
        FreeEnvironmentStringsA(block);
        return FALSE;
    }
    count=0;
    for (char *p=block;*p;p+=strlen(p)+1) if (*p!='=') entries[count++]=p;
    MSVCRT__environ=entries;
    environment=block;
    return TRUE;
}

int CDECL _initialize_narrow_environment(void)
{
    return InitOnceExecuteOnce(&env_once,init_environ,NULL,NULL) ? 0 : -1;
}

BOOL WINAPI DllMain(HINSTANCE image,DWORD reason,void *reserved)
{
    if (reason==DLL_PROCESS_ATTACH) {
        sse2_supported=IsProcessorFeaturePresent(PF_XMMI64_INSTRUCTIONS_AVAILABLE);
        data_slot=TlsAlloc();
        if (data_slot==TLS_OUT_OF_INDEXES) return FALSE;
        msvcrt_init_mt_locks();
    } else if ((reason==DLL_THREAD_DETACH || reason==DLL_PROCESS_DETACH) &&
               data_slot!=TLS_OUT_OF_INDEXES) {
        void *value=TlsGetValue(data_slot);
        if (value) HeapFree(GetProcessHeap(),0,value);
        if (reason==DLL_PROCESS_DETACH) {
            if (environment) FreeEnvironmentStringsA(environment);
            if (MSVCRT__environ) HeapFree(GetProcessHeap(),0,MSVCRT__environ);
            msvcrt_free_locks();
            TlsFree(data_slot);
        }
    }
    return TRUE;
}
#define assert(expr) do { if (!(expr)) __builtin_trap(); } while (0)
#include "wine-msvcrt32.inc"
#undef _MSVCR_VER
#define _MSVCR_VER 140
static _invalid_parameter_handler invalid_parameter_handler;
#include "wine-msvcrt32-parameters.inc"
#undef MSVCRT_CHECK_PMT
#define MSVCRT_INVALID_PMT(expr,error) (*_errno()=(error),_invalid_parameter_noinfo())
#define MSVCRT_CHECK_PMT_ERR(expr,error) ((expr) || (MSVCRT_INVALID_PMT(expr,error),0))
#define MSVCRT_CHECK_PMT(expr) MSVCRT_CHECK_PMT_ERR(expr,EINVAL)
#include "wine-msvcrt32-checked.inc"
double CDECL frexp(double,int *);
#include "../dlls/ucrtbase-convert.h"
#include "../dlls/ucrtbase-printf.h"
#undef _MSVCR_VER
#define _MSVCR_VER 0

char *CDECL getenv(const char *name)
{
    return InitOnceExecuteOnce(&env_once,init_environ,NULL,NULL) ? getenv_helper(name) : NULL;
}
#include <stdarg.h>
#define TRYLEVEL_END (-1)
typedef void *PSCOPETABLE;
#define __ASM_NAME(name) "_" name
#define __ASM_GLOBAL_FUNC(name,code) __asm__(".text\n.globl _" #name "\n_" #name ":\n\t" code "\n");
#include "wine-msvcrt32-jump.inc"

__declspec(noreturn) void CDECL __wine_longjmp(const _JUMP_BUFFER *,int);
__declspec(noreturn) void CDECL longjmp(_JUMP_BUFFER *jmp,int value)
{
    if (jmp->Cookie!=MSVCRT_JMP_MAGIC) ExitProcess(0xc0000029);
    if (jmp->Registration!=__readfsdword(0))
        _global_unwind2((EXCEPTION_REGISTRATION_RECORD *)jmp->Registration);
    if (jmp->Registration!=__readfsdword(0)) ExitProcess(0xc0000029);
    if (jmp->UnwindFunc) ((MSVCRT_unwind_function)jmp->UnwindFunc)(jmp);
    __wine_longjmp(jmp,value ? value : 1);
}


/* Wine's bundled compiler-rt implements the 64-bit division used by
 * strtod and strtoi64 on a 32-bit target. */
#include "udivmoddi4.c"
#include "udivdi3.c"
#include "divdi3.c"

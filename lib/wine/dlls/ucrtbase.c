/* Wine UCRT guest routines from its msvcrt parent and bundled musl.
 * SPDX-License-Identifier: LGPL-2.1-or-later AND MIT */
#define WIN32_LEAN_AND_MEAN
#define _CRTBLD
#define _SECIMP
#include <windows.h>
#include <errno.h>
#include <fcntl.h>
#include <float.h>
#include <limits.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <signal.h>
#include "../../process/process-services.h"
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define ERR(...) ((void)0)
#define FIXME(...) ((void)0)
#define _MSVCR_VER 140
#define CXX_EXCEPTION 0xe06d7363u
#define DECLSPEC_HOTPATCH
#define ARRAY_SIZE(value) (sizeof(value) / sizeof((value)[0]))
#define FORCE_EVAL(expr) do { volatile float result = (expr); (void)result; } while (0)
#define STRUNCATE 80
#ifndef _TRUNCATE
#define _TRUNCATE ((size_t)-1)
#endif
typedef double double_t;
/* The runtime's filter declarations use unsigned 32-bit exception codes. */
typedef DWORD NTSTATUS;
typedef LONG __msvcrt_long;
typedef ULONG __msvcrt_ulong;
typedef void (CDECL *_INITTERMFUN)(void);
typedef int (CDECL *_INITTERM_E_FN)(void);
/* Windows CRT classification values from Wine include/msvcrt/math.h. */
enum { FP_SUBNORMAL = -2, FP_NORMAL, FP_ZERO, FP_INFINITE, FP_NAN };

int CDECL _callnewh(size_t);
void CDECL _invalid_parameter_noinfo(void);
/* The strict invalid-argument entry point terminates even if the application
 * has installed a recoverable invalid-parameter handler. */
void CDECL execute_invoke_watson(const WCHAR *expression,const WCHAR *function,
    const WCHAR *file,UINT line,uintptr_t reserved)
{
    TerminateProcess(GetCurrentProcess(),0xc0000409u); /* STATUS_STACK_BUFFER_OVERRUN */
    __builtin_unreachable();
}
char *CDECL _strdup(const char *);
static int crt_check(int valid, int error);
#define MSVCRT_CHECK_PMT(expr) crt_check(!!(expr), EINVAL)
#define MSVCRT_CHECK_PMT_ERR(expr, error) crt_check(!!(expr), error)
#define MSVCRT_INVALID_PMT(expr, error) ((void)crt_check(0, error))
#define isfinite(x) __builtin_isfinite(x)

/* Wine's data.c process state for the stream defaults and application type. */
unsigned int MSVCRT__commode;
int MSVCRT__fmode = _O_TEXT;
int MSVCRT_app_type;

/* ABI and error codes from Wine include/msvcrt/math.h and msvcrt/math.c. */
struct _exception {
    int type;
    char *name;
    double arg1, arg2, retval;
};
enum { _DOMAIN = 1, _SING, _OVERFLOW, _UNDERFLOW };
typedef int (CDECL *MSVCRT_matherr_func)(struct _exception *);
static MSVCRT_matherr_func MSVCRT_default_matherr_func;

typedef int (CDECL *MSVCRT_new_handler_func)(size_t);
static MSVCRT_new_handler_func MSVCRT_new_handler;
static LONG MSVCRT_new_mode;
struct __std_exception_data {
    char *what;
    char dofree;
};
typedef struct { int this_offset,vbase_descr,vbase_offset; } this_ptr_offsets;

#include "ucrtbase-runtime.h"
#include "wine-ucrt-error-text.inc"
#include "wine-ucrt-div.inc"

unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
static BOOL crt_random(void *output,ULONG bytes)
{
    return GuiRequest(NULL,GUI_GUEST_RANDOM,bytes,output)!=0;
}
#define RtlGenRandom crt_random
#define strerror_s execute_strerror_s
#include "wine-functions.inc"
#undef strerror_s
#undef RtlGenRandom

int CDECL __uncaught_exceptions(void)
{
    return *__processing_throw();
}

typedef unsigned (WINAPI *_beginthreadex_start_routine_t)(void *);
typedef struct {
    HANDLE thread;
    _beginthreadex_start_routine_t start_address_ex;
    void *arglist;
} _beginthread_trampoline_t;
#include "wine-ucrt-thread.inc"

#include "ucrtbase-startup.h"
#include "wine-ucrt-path.inc"
#include "wine-ucrt-recalloc.inc"
#include "ucrtbase-locale.h"
#include "ucrtbase-printf.h"
#include "ucrtbase-scanf.h"
#include "wine-ucrt-legacy-scanf.inc"
#include "ucrtbase-time.h"
#include "ucrtbase-file.h"

typedef void (CDECL *_purecall_handler)(void);
static _purecall_handler purecall_handler;

/* Wine routes the fatal R6025 diagnostic through its error mode. Use the
 * guest's stderr endpoint for the console diagnostic. */
static void purecall_fatal(void)
{
    static const char text[] = "\nruntime error R6025\n";
    DWORD written;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), text, sizeof(text) - 1, &written, NULL);
    _exit(255);
}

#define _amsg_exit(error) purecall_fatal()
#include "wine-ucrt-purecall.inc"
#undef _amsg_exit

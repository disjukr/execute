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
#include "ucrtbase-math.h"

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
#include "wine-ucrt-fpclass.inc"

unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
#include "../../process/bulk.h"

/* Wine's memcpy also supports overlap. Load both ends before storing
 * either, and keep every load inside the requested range. Constant
 * widths let clang use unaligned guest loads even with -fno-builtin. */
static inline void *copy_small(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
#define COPY_ENDS(width) do { \
        unsigned char first[width], last[width]; \
        __builtin_memcpy(first, s, width); \
        __builtin_memcpy(last, s + n - (width), width); \
        __builtin_memcpy(d, first, width); \
        __builtin_memcpy(d + n - (width), last, width); \
    } while (0)
    if (n >= 16) COPY_ENDS(16);
    else if (n >= 8) COPY_ENDS(8);
    else if (n >= 4) COPY_ENDS(4);
    else if (n >= 2) COPY_ENDS(2);
    else if (n) *d = *s;
#undef COPY_ENDS
    return dst;
}

static BOOL crt_random(void *output,ULONG bytes)
{
    return GuiRequest(NULL,GUI_GUEST_RANDOM,bytes,output)!=0;
}
#define RtlGenRandom crt_random
struct compact_file;
int CDECL fflush(struct compact_file *);
#define strerror_s execute_strerror_s
#include "wine-functions.inc"
#undef strerror_s
#undef RtlGenRandom

#include "ucrtbase-type-info.h"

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
#include "wine-ucrt-recalloc.inc"
#include "ucrtbase-locale.h"
#include "wine-ucrt-path.inc"
#include "ucrtbase-printf.h"
#include "ucrtbase-scanf.h"
#include "wine-ucrt-legacy-scanf.inc"
#include "ucrtbase-time.h"
#include "ucrtbase-file.h"
#include "ucrtbase-stat.h"
#include "wine-ucrt-open.inc"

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

static void crt_report_diagnostic(const WCHAR *title,const WCHAR *text)
{
    if (MSVCRT_app_type==2)
    {
        HMODULE user32=GetModuleHandleW(L"user32.dll");
        if (user32)
        {
            typedef int (WINAPI *show_message)(HWND,LPCWSTR,LPCWSTR,UINT);
            show_message show=(show_message)GetProcAddress(user32,"MessageBoxW");
            if (show) { show(NULL,text,title,MB_OK|MB_ICONERROR); return; }
        }
    }
    char utf8[2304];
    DWORD written;
    int bytes=WideCharToMultiByte(CP_UTF8,0,text,-1,utf8,sizeof(utf8),NULL,NULL);
    if (bytes>1) WriteFile(GetStdHandle(STD_ERROR_HANDLE),utf8,bytes-1,&written,NULL);
}

void CDECL _amsg_exit(int code)
{
    WCHAR text[80];
    crt_bounded_wide_printf(text,ARRAY_SIZE(text),L"\nruntime error R60%d\n",code);
    crt_report_diagnostic(L"Runtime error",text);
    _exit(255);
}

void DECLSPEC_NORETURN CDECL _wassert(const WCHAR *expression,const WCHAR *file,unsigned int line)
{
    WCHAR text[768];
    crt_bounded_wide_printf(text,ARRAY_SIZE(text),L"Assertion failed: %ls, file %ls, line %u\n\n",
                            expression,file,line);
    crt_report_diagnostic(L"Assertion failed",text);
    abort();
}

/* Windows guest bindings for the extracted Wine UCRT functions.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
LONG WINAPI RtlFlsAlloc(PFLS_CALLBACK_FUNCTION, ULONG *);
LONG WINAPI RtlFlsFree(ULONG);
LONG WINAPI RtlFlsGetValue(ULONG, void **);
LONG WINAPI RtlFlsSetValue(ULONG, void *);

typedef void (CDECL *terminate_function)(void);
typedef struct {
    int thread_errno;
    ULONG thread_doserrno;
    HANDLE handle;
    unsigned int random_seed;
    EXCEPTION_RECORD *exc_record;
    CONTEXT *ctx_record;
    void *xcptinfo;
    int processing_throw;
    unsigned int locale_flags;
    _invalid_parameter_handler invalid_parameter_handler;
    terminate_function terminate_handler;
} thread_data_t;

static ULONG thread_slot = FLS_OUT_OF_INDEXES;
static _invalid_parameter_handler invalid_parameter_handler;

static void WINAPI free_thread_data(void *data)
{
    HeapFree(GetProcessHeap(), 0, data);
}

static thread_data_t *msvcrt_get_thread_data(void)
{
    ULONG slot = __atomic_load_n(&thread_slot, __ATOMIC_ACQUIRE);
    thread_data_t *data = NULL;

    if (slot == FLS_OUT_OF_INDEXES)
    {
        ULONG allocated;
        if (RtlFlsAlloc(free_thread_data, &allocated) < 0) ExitProcess(ENOMEM);
        if (!__atomic_compare_exchange_n(&thread_slot, &slot, allocated, FALSE,
                                         __ATOMIC_RELEASE, __ATOMIC_ACQUIRE))
            RtlFlsFree(allocated);
        else
            slot = allocated;
    }
    /* Wine returns STATUS_INVALID_PARAMETER when this fiber has no FLS data. */
    RtlFlsGetValue(slot, (void **)&data);
    if (!data)
    {
        data = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*data));
        if (!data) ExitProcess(ENOMEM);
        data->random_seed = 1;
        if (RtlFlsSetValue(slot, data) < 0)
        {
            free_thread_data(data);
            ExitProcess(ENOMEM);
        }
    }
    return data;
}

static void *msvcrt_heap_alloc(DWORD flags, size_t size)
{
    return HeapAlloc(GetProcessHeap(), flags, size);
}

static void *msvcrt_heap_realloc(DWORD flags, void *block, size_t size)
{
    return HeapReAlloc(GetProcessHeap(), flags, block, size);
}

static BOOL msvcrt_heap_free(void *block)
{
    return !block || HeapFree(GetProcessHeap(), 0, block);
}

typedef void (CDECL *_PVFV)(void);
typedef struct {
    _PVFV *_first;
    _PVFV *_last;
    _PVFV *_end;
} _onexit_table_t;
typedef void (WINAPI *_tls_callback_type)(void *, ULONG, void *);

static _onexit_table_t MSVCRT_atexit_table;
static _tls_callback_type tls_atexit_callback;
static CRITICAL_SECTION MSVCRT_onexit_cs = { NULL, -1, 0, NULL, NULL, 0 };
static CRITICAL_SECTION exit_lock = { NULL, -1, 0, NULL, NULL, 0 };
static CRITICAL_SECTION heap_lock = { NULL, -1, 0, NULL, NULL, 0 };
#define LOCK_EXIT EnterCriticalSection(&exit_lock)
#define UNLOCK_EXIT LeaveCriticalSection(&exit_lock)
#define LOCK_HEAP EnterCriticalSection(&heap_lock)
#define UNLOCK_HEAP LeaveCriticalSection(&heap_lock)

typedef void (CDECL *__sighandler_t)(int);
typedef void (CDECL *float_handler)(int, int);
static __sighandler_t sighandlers[NSIG];
static unsigned int MSVCRT_abort_behavior = _WRITE_ABORT_MSG | _CALL_REPORTFAULT;
/* Microsoft floating-point signal codes from Wine include/msvcrt/float.h. */
enum {
    _FPE_INVALID = 0x81, _FPE_DENORMAL, _FPE_ZERODIVIDE, _FPE_OVERFLOW,
    _FPE_UNDERFLOW, _FPE_INEXACT, _FPE_STACKOVERFLOW = 0x8a, _FPE_EXPLICITGEN = 0x8c
};
static const struct {
    DWORD status;
    int signal;
} float_exception_map[] = {
    {EXCEPTION_FLT_DENORMAL_OPERAND, _FPE_DENORMAL},
    {EXCEPTION_FLT_DIVIDE_BY_ZERO, _FPE_ZERODIVIDE},
    {EXCEPTION_FLT_INEXACT_RESULT, _FPE_INEXACT},
    {EXCEPTION_FLT_INVALID_OPERATION, _FPE_INVALID},
    {EXCEPTION_FLT_OVERFLOW, _FPE_OVERFLOW},
    {EXCEPTION_FLT_STACK_CHECK, _FPE_STACKOVERFLOW},
    {EXCEPTION_FLT_UNDERFLOW, _FPE_UNDERFLOW},
};

typedef struct {
    char *name;
    char mangled[1];
} type_info140;

void __cdecl _exit(int);
static int crt_check(int valid, int error)
{
    if (!valid)
    {
        *_errno() = error;
        _invalid_parameter_noinfo();
    }
    return valid;
}

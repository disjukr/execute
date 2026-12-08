/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Ordinary AMD64 compiler-generated Win32 exception scopes. No guest
 * memory fault, debugger, imported OS images or host exception handlers. */
#include <windows.h>
#include <excpt.h>

#define WINE_STUB_CODE 0x80000100u
#define FIXTURE_ORDINAL 73u

#if !defined(EXECUTE_SEH_CONTROL)
static int is_ordinal(void)
{
    const WCHAR *const cmd=GetCommandLineW();
    if (!cmd) return 0;
    const WCHAR *end=cmd;
    while (*end) ++end;
    return end!=cmd && end[-1]==L'o';
}

#if defined(EXECUTE_DELAY_OBSERVE) || defined(EXECUTE_DELAY_RAISE)
extern char __ImageBase;
typedef int (*fixture_proc)(void);
__declspec(dllimport) int FixtureNamedEntry(void);
__declspec(dllimport) int FixtureOrdinalEntry(void);
__declspec(dllimport) fixture_proc ResolveDelayLoadedAPI(void *,const void *,void *,
    fixture_proc (*)(const char *,const char *),fixture_proc *,unsigned);
static int same_ascii(const char *left,const char *right)
{
    while (*left && *left==*right) { ++left; ++right; }
    return *left==*right;
}
#endif
#endif

#if defined(EXECUTE_SEH_CONTROL)
unsigned start(void)
{
    return GetCurrentThreadId() && GetCurrentProcessId() ? 42 : 9;
}
#elif defined(EXECUTE_DELAY_OBSERVE)
static unsigned callbacks;
static int replacement(void) { return 42; }

static fixture_proc observe(const char *dll,const char *entry)
{
    ++callbacks;
    if (!same_ascii(dll,"delay-exception-target.dll")) return NULL;
    if (is_ordinal() ? (ULONG_PTR)entry!=FIXTURE_ORDINAL :
        (ULONG_PTR)entry<=65535 || !same_ascii(entry,"FixtureNamedEntry")) return NULL;
    return replacement;
}

fixture_proc __delayLoadHelper2(const void *desc,fixture_proc *slot)
{
    return ResolveDelayLoadedAPI(&__ImageBase,desc,NULL,observe,slot,0);
}

unsigned start(void)
{
    const int value=is_ordinal() ? FixtureOrdinalEntry() : FixtureNamedEntry();
    return value==42 && callbacks==1 ? 42 : 6;
}
#else
static const char missing_module[]="ExecuteFixtureDependency.dll";
static const char missing_function[]="UnprovidedFixtureEntry";
static ULONG_PTR second_slot(void)
{
    return is_ordinal() ? FIXTURE_ORDINAL : (ULONG_PTR)missing_function;
}

__attribute__((noinline))
static void raise_wine_shape(void)
{
    ULONG_PTR args[2]={(ULONG_PTR)missing_module,second_slot()};
    RaiseException(WINE_STUB_CODE,EXCEPTION_NONCONTINUABLE,2,args);
}
#if defined(EXECUTE_SEH_UNHANDLED)
unsigned start(void)
{
    raise_wine_shape();
    return 10; /* Must not execute. Exact guest termination is 0x80000100. */
}
#elif defined(EXECUTE_SEH_NESTED)
__declspec(dllimport) void *__stdcall RtlPcToFileHeader(void *, void **);
static volatile unsigned stage;
static DWORD owner_tid;
static ULONG_PTR expected_second;

#ifdef EXECUTE_DELAY_RAISE
__declspec(dllimport) fixture_proc DelayLoadFailureHook(const char *,const char *);
fixture_proc __delayLoadHelper2(const void *desc,fixture_proc *slot)
{
    return ResolveDelayLoadedAPI(&__ImageBase,desc,NULL,DelayLoadFailureHook,slot,0);
}
#endif

static int inspect(EXCEPTION_POINTERS *p)
{
    /* The handler is invoked while searching, before the inner finally. */
    if (!p || !p->ExceptionRecord || !p->ContextRecord || stage!=2 ||
        !owner_tid || GetCurrentThreadId()!=owner_tid) return EXCEPTION_CONTINUE_SEARCH;
    const EXCEPTION_RECORD *rec=p->ExceptionRecord;
    const CONTEXT *ctx=p->ContextRecord;
    void *base=NULL;
    if (rec->ExceptionCode!=WINE_STUB_CODE || rec->ExceptionFlags!=EXCEPTION_NONCONTINUABLE ||
        rec->ExceptionRecord || rec->NumberParameters!=2 ||
        (ctx->ContextFlags&CONTEXT_CONTROL)!=CONTEXT_CONTROL || !ctx->Rsp ||
        !ctx->Rip || ctx->Rip!=(ULONG_PTR)rec->ExceptionAddress ||
        !RtlPcToFileHeader(rec->ExceptionAddress,&base) ||
        base!=(void *)GetModuleHandleW(L"kernelbase.dll"))
        return EXCEPTION_CONTINUE_SEARCH;
#ifdef EXECUTE_DELAY_RAISE
    if (!rec->ExceptionInformation[0] ||
        !same_ascii((const char *)rec->ExceptionInformation[0],"delay-exception-target.dll") ||
        (is_ordinal() ? rec->ExceptionInformation[1]!=FIXTURE_ORDINAL :
         rec->ExceptionInformation[1]<=65535 ||
         !same_ascii((const char *)rec->ExceptionInformation[1],"FixtureNamedEntry")))
        return EXCEPTION_CONTINUE_SEARCH;
#else
    if (rec->ExceptionInformation[0]!=(ULONG_PTR)missing_module ||
        rec->ExceptionInformation[1]!=expected_second) return EXCEPTION_CONTINUE_SEARCH;
#endif
    stage=3;
    return EXCEPTION_EXECUTE_HANDLER; /* Never continue a noncontinuable raise. */
}

__attribute__((noinline))
static void call_with_cleanup(void)
{
    __try {
        stage=2;
#ifdef EXECUTE_DELAY_RAISE
        if (is_ordinal()) FixtureOrdinalEntry();
        else FixtureNamedEntry();
#else
        raise_wine_shape();
#endif
        stage=90;
    } __finally {
        stage=stage==3 && AbnormalTermination() ? 4 : 91;
    }
}

unsigned start(void)
{
    owner_tid=GetCurrentThreadId();
    expected_second=second_slot();
    stage=1;
    __try {
        call_with_cleanup();
        stage=92;
    } __except (inspect(GetExceptionInformation())) {
        if (stage!=4 || GetExceptionCode()!=WINE_STUB_CODE ||
            GetCurrentThreadId()!=owner_tid) return 8;
        stage=5;
    }
    return stage==5 ? 42 : 7;
}
#else
#error Select one guest fixture tier
#endif
#endif

/* Platform primitives for Wine's wasm64 runtime. */
#include "../../process/process-services.h"
#include "ntstatus.h"
#include "winerror.h"

#include "loader-platform.h"
#include "ntdll_misc.h"
#include "wine/list.h"
static void *no_debug_info_marker = (void *)(ULONG_PTR)-1;
#define crit_section_get_name(cs) ""
WINE_DEFAULT_DEBUG_CHANNEL(sync);
WINE_DECLARE_DEBUG_CHANNEL(relay);

extern BOOL guestCas128(LONGLONG *, LONGLONG, LONGLONG, LONGLONG *);
#undef InterlockedCompareExchange128
#define InterlockedCompareExchange128 guestCas128
#include "wine-sync.inc"

extern unsigned process_call(unsigned,unsigned,unsigned,const WCHAR *,const WCHAR *,unsigned *);
/* This runtime creates address-backed critical sections. */
NTSTATUS WINAPI NtReleaseSemaphore(HANDLE sem,LONG count,ULONG *previous) { return STATUS_NOT_SUPPORTED; }
void WINAPI RtlRaiseStatus(NTSTATUS status) { __builtin_trap(); }

/* No activation contexts are registered in this process profile. */
NTSTATUS WINAPI RtlActivateActivationContext(DWORD f, struct _ACTIVATION_CONTEXT *h, ULONG_PTR *cookie) { __builtin_trap(); }
void WINAPI RtlDeactivateActivationContext(ULONG f, ULONG_PTR cookie) { __builtin_trap(); }
NTSTATUS WINAPI NtSetInformationProcess(HANDLE h, PROCESSINFOCLASS c, void *p, ULONG n) {
    return STATUS_NOT_IMPLEMENTED;
}
NTSTATUS WINAPI NtUnmapViewOfSection(HANDLE process, void *addr) { return STATUS_NOT_IMPLEMENTED; }
void WINAPI RtlReleaseActivationContext(struct _ACTIVATION_CONTEXT *ctx) { __builtin_trap(); }

/* Wine coordinates peer termination before the Workers exit. */
extern void end_process(DWORD status) __attribute__((noreturn));
NTSTATUS WINAPI NtTerminateProcess(HANDLE process, LONG status)
{
    if (process && process != NtCurrentProcess()) return STATUS_INVALID_HANDLE;
    unsigned code;
    NTSTATUS ret = process_call(RPC_PROCESS_TERMINATE, HandleToULong(process), status, NULL, NULL, &code);
    if (ret || !process) return ret;
    end_process(code);
}

#include <assert.h>
extern void enter_fls_callback(ULONG_PTR callback, ULONG_PTR value);
#include "wine-fls.inc"

/* No activation contexts are created in this profile. */
void WINAPI RtlFreeThreadActivationContextStack(void) {}

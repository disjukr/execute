/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Per-thread nesting and mode, separate from broader COM apartment state.
 * One slot shared across guest threads, freed with the process. */
static volatile LONG apartment_slot=-1;
static volatile LONG main_sta_tid;
#if !defined(EXECUTE_WINRT_APARTMENT_FIXTURE) && !defined(EXECUTE_WINRT_PACKAGE_CATALOG)
static void clear_guest_context(void);
static void revoke_apartment_classes(DWORD);
#else
static void revoke_apartment_classes(DWORD apt) {}
#endif
#include "mta-usage.h"

static HRESULT enter_explicit_apartment(RO_INIT_TYPE mode)
{
    if (mode!=RO_INIT_SINGLETHREADED && mode!=RO_INIT_MULTITHREADED) return E_INVALIDARG;
    LONG slot=InterlockedCompareExchange(&apartment_slot,-1,-1);
    if (slot==-1) {
        DWORD candidate=TlsAlloc();
        if (candidate==TLS_OUT_OF_INDEXES) return E_OUTOFMEMORY;
        slot=InterlockedCompareExchange(&apartment_slot,(LONG)candidate,-1);
        if (slot==-1) slot=(LONG)candidate;
        else TlsFree(candidate);
    }
    uintptr_t state=(uintptr_t)TlsGetValue(slot);
    if (state && (state&1)!=(unsigned)mode) return RPC_E_CHANGED_MODE;
    if (state>UINTPTR_MAX-2) return E_OUTOFMEMORY;
    const BOOL new_mta=!state && mode==RO_INIT_MULTITHREADED;
    if (new_mta) {
        HRESULT status=guest_mta_thread_hold(MTA_HOLD_EXPLICIT,FALSE);
        if (FAILED(status)) return status;
    }
    if (!TlsSetValue(slot,(void *)(state ? state+2 : 2+(unsigned)mode))) {
        if (new_mta) guest_clear_mta_thread_holds(MTA_HOLD_EXPLICIT);
        return E_OUTOFMEMORY;
    }
    if (!state && mode==RO_INIT_SINGLETHREADED)
        InterlockedCompareExchange(&main_sta_tid,GetCurrentThreadId(),0);
    return state ? S_FALSE : S_OK;
}

static void leave_explicit_apartment(void)
{
    LONG slot=InterlockedCompareExchange(&apartment_slot,-1,-1);
    if (slot==-1) return;
    uintptr_t state=(uintptr_t)TlsGetValue(slot);
    if (!state || !TlsSetValue(slot,(void *)(state>=4 ? state-2 : 0)) || state>=4) return;
    guest_clear_mta_thread_holds(MTA_HOLD_EXPLICIT|MTA_HOLD_IMPLICIT);
    if (state==2) InterlockedCompareExchange(&main_sta_tid,0,GetCurrentThreadId());
#if !defined(EXECUTE_WINRT_APARTMENT_FIXTURE) && !defined(EXECUTE_WINRT_PACKAGE_CATALOG)
    if (!(state&1)) revoke_apartment_classes(GetCurrentThreadId());
    clear_guest_context();
#endif
}

static uintptr_t explicit_apartment_state(void)
{
    LONG slot=InterlockedCompareExchange(&apartment_slot,-1,-1);
    return slot<0 ? 0 : (uintptr_t)TlsGetValue(slot);
}

static uintptr_t effective_apartment_state(void)
{
    uintptr_t state=explicit_apartment_state();
    return state ? state : guest_has_mta() ? 3 : 0;
}

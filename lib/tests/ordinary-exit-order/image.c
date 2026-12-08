/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "trace.h"

static struct trace *shared;
static volatile LONG initial_attach;
static HINSTANCE own;
__thread static volatile DWORD tls_value=17;
__thread static volatile DWORD tls_zero;
DWORD _tls_index;
#pragma section(".tls", long, read, write)
#pragma section(".tls$ZZZ", long, read, write)
__declspec(allocate(".tls")) static char tls_begin;
__declspec(allocate(".tls$ZZZ")) static char tls_end;

static void WINAPI notify(void *base,DWORD reason,void *reserved)
{
    if (reason==DLL_PROCESS_ATTACH) {
        if (base && tls_value==17 && tls_zero==0) {
            tls_value=18;
            InterlockedExchange(&initial_attach,1);
            _cputs("process:tls-attach\n");
        }
    } else if (reason==DLL_PROCESS_DETACH) {
        if (shared && GetCurrentThreadId()==shared->main_id && base==own && tls_value==18 && !tls_zero)
            _cputs("process:tls-detach\n");
    } else if (shared && GetCurrentThreadId()==shared->target_id) {
        if (base!=own || tls_zero) InterlockedExchange(&shared->error,1);
        if (reason==DLL_THREAD_ATTACH) {
            if (tls_value!=17) InterlockedExchange(&shared->error,1);
            tls_value=27;
            advance(shared,fresh,tls_attach);
        } else if (reason==DLL_THREAD_DETACH) {
            if (tls_value!=37) InterlockedExchange(&shared->error,1);
            tls_value=47;
            advance(shared,fls_leave,tls_detach);
        }
    }
}
static const PIMAGE_TLS_CALLBACK callbacks[]={notify,0};
const IMAGE_TLS_DIRECTORY64 _tls_used={
    (ULONG_PTR)&tls_begin,(ULONG_PTR)&tls_end,(ULONG_PTR)&_tls_index,(ULONG_PTR)callbacks,16,0
};

BOOL WINAPI Entry(HINSTANCE base,DWORD reason,void *reserved)
{
    if (reason==DLL_PROCESS_ATTACH) {
        if (observe(&initial_attach)!=1 || tls_value!=18 || tls_zero) return FALSE;
        own=base;
        InterlockedExchange(&initial_attach,2);
        _cputs("process:dll-attach\n");
    } else if (reason==DLL_PROCESS_DETACH) {
        if (reserved && base==own && shared && GetCurrentThreadId()==shared->main_id &&
            tls_value==18 && !tls_zero) _cputs("process:dll-detach\n");
    } else if (shared && GetCurrentThreadId()==shared->target_id) {
        if (base!=own || reserved || tls_zero) InterlockedExchange(&shared->error,1);
        if (reason==DLL_THREAD_ATTACH) {
            if (tls_value!=27) InterlockedExchange(&shared->error,1);
            advance(shared,tls_attach,dll_attach);
        } else if (reason==DLL_THREAD_DETACH) {
            if (tls_value!=47) InterlockedExchange(&shared->error,1);
            advance(shared,tls_detach,dll_detach);
        }
    }
    return TRUE;
}

BOOL WINAPI BindTrace(struct trace *s)
{
    if (shared || !s || observe(&initial_attach)!=2 || s->main_id!=GetCurrentThreadId() ||
        tls_value!=18 || tls_zero) return FALSE;
    shared=s;
    return TRUE;
}

DWORD WINAPI RunOwned(void *opaque)
{
    if (!shared || opaque!=shared || shared->target_id!=GetCurrentThreadId() ||
        !FlsSetValue(shared->fls_slot,shared) || tls_value!=27 || tls_zero)
        return 90;
    tls_value=37;
    advance(shared,dll_attach,entered);
    if (shared->owned_callback) {
        uintptr_t result=shared->owned_callback(shared);
        if (result!=callback_cookie || tls_value!=37 || tls_zero ||
            InterlockedCompareExchange(&shared->return_phase,2,1)!=1) {
            InterlockedExchange(&shared->error,1);
            return 93;
        }
    }
    ExitThread(target_exit_code);
}

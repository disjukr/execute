/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "trace.h"

static struct trace s;
static const uintptr_t final_marker=0x123456789abull;

static BOOL await(volatile LONG *p,LONG value)
{
    for (unsigned i=0;i<6000;i++) {
        if (observe(p)==value) return TRUE;
        if (WaitForSingleObject(GetCurrentThread(),1)!=WAIT_TIMEOUT) return FALSE;
    }
    return FALSE;
}

static void WINAPI on_fls(void *data)
{
    if ((uintptr_t)data==final_marker && GetCurrentThreadId()==s.main_id) {
        _cputs("process:fls\n");
        return;
    }
    if (data!=&s || GetCurrentThreadId()!=s.target_id) {
        InterlockedExchange(&s.error,1);
        return;
    }
    advance(&s,entered,fls_enter);
    if (!await(&s.release_fls,1)) InterlockedExchange(&s.error,1);
    advance(&s,fls_enter,fls_leave);
}

static DWORD WINAPI living_sibling(void *opaque)
{
    if (opaque!=&s || GetCurrentThreadId()!=s.sibling_id) return 91;
    InterlockedExchange(&s.sibling_started,1);
    return await(&s.release_sibling,1) ? sibling_exit_code : 92;
}

void Start(void)
{
    BOOL terminal=*GetCommandLineW()==L'P';
    DWORD result;
    s.main_id=GetCurrentThreadId();
    HANDLE sibling=NULL;
    if (!terminal) {
        sibling=CreateThread(NULL,0,living_sibling,&s,CREATE_SUSPENDED,&s.sibling_id);
        if (!sibling || s.sibling_id==s.main_id || ResumeThread(sibling)!=1 ||
            !await(&s.sibling_started,1)) ExitProcess(10);
    }
    s.fls_slot=FlsAlloc(on_fls);
    if (s.fls_slot==FLS_OUT_OF_INDEXES) ExitProcess(11);

    HMODULE image=LoadLibraryW(L"exit-order-helper.dll");
    BOOL (WINAPI *bind)(struct trace *)=(void *)GetProcAddress(image,"BindTrace");
    DWORD (WINAPI *run)(void *)=(void *)GetProcAddress(image,"RunOwned");
    if (!image || !bind || !run || !bind(&s) || GetModuleHandleW(L"exit-order-helper.dll")!=image)
        ExitProcess(12);
    if (terminal) {
        if (!FlsSetValue(s.fls_slot,(void *)final_marker)) ExitProcess(13);
        _cputs("process:explicit-exit\n");
        ExitThread(terminal_exit_code);
    }
    HANDLE target=CreateThread(NULL,0,run,&s,CREATE_SUSPENDED,&s.target_id);
    if (!target || !s.target_id || s.target_id==s.main_id || s.target_id==s.sibling_id ||
        ResumeThread(target)!=1 || !await(&s.phase,fls_enter)) ExitProcess(14);
    if (WaitForSingleObject(target,25)!=WAIT_TIMEOUT || !GetExitCodeThread(target,&result) ||
        result!=STILL_ACTIVE || observe(&s.phase)!=fls_enter || observe(&s.error) ||
        WaitForSingleObject(sibling,0)!=WAIT_TIMEOUT) ExitProcess(15);
    _cputs("thread:held-in-fls-unsignaled\n");
    InterlockedExchange(&s.release_fls,1);
    if (WaitForSingleObject(target,6000)!=WAIT_OBJECT_0 || !GetExitCodeThread(target,&result) ||
        result!=target_exit_code || observe(&s.phase)!=dll_detach || observe(&s.error) ||
        !CloseHandle(target) || WaitForSingleObject(sibling,0)!=WAIT_TIMEOUT)
        ExitProcess(16);
    _cputs("thread:fls-tls-dll-detach-before-signal\n");
    InterlockedExchange(&s.release_sibling,1);
    if (WaitForSingleObject(sibling,6000)!=WAIT_OBJECT_0 || !GetExitCodeThread(sibling,&result) ||
        result!=sibling_exit_code || !CloseHandle(sibling) || !FlsFree(s.fls_slot) ||
        GetModuleHandleW(L"exit-order-helper.dll")!=image)
        ExitProcess(17);
    _cputs("thread:independent-sibling-finished\n");
    ExitProcess(42);
}

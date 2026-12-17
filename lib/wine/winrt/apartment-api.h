/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Adapted from Wine combase/combase.c. USER is optional in a console
 * process. Keep the kernel wait path for MTA and for pure handle waits. */
HRESULT WINAPI CoWaitForMultipleHandles(DWORD flags, DWORD timeout, ULONG count, HANDLE *handles, DWORD *index)
{
    if (!index) return E_INVALIDARG;
    *index=0;
    if (!handles) return E_INVALIDARG;
    if (!count) return RPC_E_NO_SYNC;
    if (count>MAXIMUM_WAIT_OBJECTS) return E_INVALIDARG;
    const BOOL all=!!(flags&COWAIT_WAITALL),alertable=!!(flags&COWAIT_ALERTABLE);
    const uintptr_t apartment=explicit_apartment_state();
    DWORD start=GetTickCount();
    DWORD result;
    /* A message queue as an extra object in WAITALL would require a
     * message as well as every handle to signal. */
    HMODULE user=!all && count<MAXIMUM_WAIT_OBJECTS && apartment && !(apartment&1)
        ? GetModuleHandleW(L"user32.dll") : NULL;
    typedef DWORD (WINAPI *wait_fn)(DWORD,const HANDLE *,DWORD,DWORD,DWORD);
    wait_fn wait=user ? (wait_fn)GetProcAddress(user,"MsgWaitForMultipleObjectsEx") : NULL;
    if (!wait) result=WaitForMultipleObjectsEx(count,handles,all,timeout,alertable);
    else {
        BOOL (WINAPI *peek)(MSG *,HWND,UINT,UINT,UINT)=(void *)GetProcAddress(user,"PeekMessageW");
        BOOL (WINAPI *translate)(const MSG *)=(void *)GetProcAddress(user,"TranslateMessage");
        LRESULT (WINAPI *dispatch)(const MSG *)=(void *)GetProcAddress(user,"DispatchMessageW");
        void (WINAPI *post_quit)(int)=(void *)GetProcAddress(user,"PostQuitMessage");
        if (!peek || !translate || !dispatch || !post_quit) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
        BOOL quit=FALSE;
        int exit_code=0;
        DWORD mode=(alertable ? MWMO_ALERTABLE : 0) |
                   ((flags&COWAIT_INPUTAVAILABLE) ? MWMO_INPUTAVAILABLE : 0);
        for (;;) {
            DWORD elapsed=GetTickCount()-start;
            DWORD remaining=timeout==INFINITE ? INFINITE : elapsed>=timeout ? 0 : timeout-elapsed;
            result=wait(count,handles,remaining,QS_SENDMESSAGE|QS_ALLPOSTMESSAGE|QS_PAINT,mode);
            if (result!=WAIT_OBJECT_0+count) break;
            /* No apartment window in the guest. Observe posted input once
             * and leave normal application messages for the outer loop. */
            MSG msg;
            peek(&msg,NULL,0,0,PM_QS_POSTMESSAGE|PM_NOREMOVE|PM_NOYIELD);
            mode&=~MWMO_INPUTAVAILABLE;
            for (unsigned i=0;i<100;i++) {
                if (!peek(&msg,NULL,WM_DDE_FIRST,WM_DDE_LAST,PM_REMOVE|PM_NOYIELD) &&
                    !peek(&msg,NULL,0,0,PM_QS_PAINT|PM_QS_SENDMESSAGE|PM_REMOVE|PM_NOYIELD)) break;
                if (msg.message==WM_QUIT) { quit=TRUE; exit_code=msg.wParam; }
                else { translate(&msg); dispatch(&msg); }
            }
            if (timeout!=INFINITE && GetTickCount()-start>=timeout) {
                result=WaitForMultipleObjectsEx(count,handles,FALSE,0,alertable);
                break;
            }
        }
        if (quit) post_quit(exit_code);
    }
    if (result==WAIT_TIMEOUT) return RPC_S_CALLPENDING;
    if (result==WAIT_FAILED) return HRESULT_FROM_WIN32(GetLastError());
    *index=result;
    return S_OK;
}

#ifdef EXECUTE_WINRT_APARTMENT_FIXTURE
#include "apartment-fixture.h"
#else
/* Wine's explicit COM and WinRT initialization share the same per-thread
 * nesting and reject a change between the STA and MTA models. */
HRESULT WINAPI CoInitializeEx(void *reserved, DWORD model)
{
    (void)reserved;
#ifndef EXECUTE_WINRT_PACKAGE_CATALOG
    notify_spies(before_init,model,S_OK);
#endif
    HRESULT hr=enter_explicit_apartment(model & COINIT_APARTMENTTHREADED ?
        RO_INIT_SINGLETHREADED : RO_INIT_MULTITHREADED);
#ifndef EXECUTE_WINRT_PACKAGE_CATALOG
    hr=notify_spies(after_init,model,hr);
#endif
    return hr;
}

void WINAPI CoUninitialize(void)
{
#ifndef EXECUTE_WINRT_PACKAGE_CATALOG
    notify_spies(before_uninit,0,S_OK);
#endif
    leave_explicit_apartment();
#ifndef EXECUTE_WINRT_PACKAGE_CATALOG
    notify_spies(after_uninit,0,S_OK);
#endif
}

HRESULT WINAPI CoGetApartmentType(APTTYPE *type, APTTYPEQUALIFIER *qualifier)
{
    if (!type || !qualifier) return E_INVALIDARG;
    const uintptr_t state=explicit_apartment_state();
    const DWORD main_sta=(DWORD)InterlockedCompareExchange(&main_sta_tid,0,0);
    *qualifier=APTTYPEQUALIFIER_NONE;
    if (!state && guest_has_mta()) {
        *type=APTTYPE_MTA;
        *qualifier=APTTYPEQUALIFIER_IMPLICIT_MTA;
        return S_OK;
    }
    *type=!state ? APTTYPE_CURRENT : state&1 ? APTTYPE_MTA :
        GetCurrentThreadId()==main_sta ? APTTYPE_MAINSTA : APTTYPE_STA;
    return state ? S_OK : CO_E_NOTINITIALIZED;
}
#endif

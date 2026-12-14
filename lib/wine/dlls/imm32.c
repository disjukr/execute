/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <windows.h>
#include <imm.h>

/* AMD64 TEB.Win32ClientInfo[0] is shared with the guest text services.
 * Keep the thread-manager bit separate from the legacy input context. */
static ULONG_PTR *client_flags(void)
{
    return (ULONG_PTR *)((BYTE *)NtCurrentTeb()+0x800);
}

void WINAPI CtfImmCoUninitialize(void)
{
    /* Clear only the thread's IMM COM initialization bit. The browser
     * input path owns no CoInitialize reference to release. */
    *client_flags() &= ~(ULONG_PTR)0x80;
}

DWORD WINAPI CtfImmGetTMAEFlags(void)
{
    /* No legacy IME profile, remote keyboard or protected text service is
     * installed by the browser. Preserve the per-thread activation flag. */
    return (*client_flags() & 0x2000) ? 8 : 0;
}

BOOL WINAPI CtfImmIsCiceroStartedInThread(void)
{
    return !!(*client_flags() & 0x200);
}

HRESULT WINAPI CtfImmSetCiceroStartInThread(BOOL started)
{
    if (started) *client_flags() |= 0x200;
    else *client_flags() &= ~(ULONG_PTR)0x200;
    return S_OK;
}

/* The browser owns composition and sends committed text through the guest
 * input queue. No guest HWND has a legacy input context associated with it. */
BOOL WINAPI ImmDisableIME(DWORD thread)
{
    /* Wine accepts only the calling thread, zero, or the whole process.
     * All guest threads already have legacy HIMCs disabled. Keep TSF and
     * browser composition independent of this request. */
    DWORD current=*(DWORD *)((BYTE *)NtCurrentTeb()+0x48);
    return !thread || thread==current || thread==MAXDWORD;
}

static HIMC NtUserGetWindowInputContext(HWND hwnd)
{
    return NULL;
}

HRESULT WINAPI CtfImmLastEnabledWndDestroy(HWND hwnd)
{
    /* There is no active legacy text service or input context to stop. */
    return S_OK;
}

#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#include "wine-functions.inc"

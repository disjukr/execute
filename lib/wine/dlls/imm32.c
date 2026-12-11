/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <windows.h>
#include <imm.h>

/* The browser owns composition and sends committed text through the guest
 * input queue. No guest HWND has a legacy input context associated with it. */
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

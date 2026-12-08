/*
 * Common dialog string and error handling, adapted from Wine comdlg32
 * (filedlg.c and cdlg32.c).
 *
 * Copyright 1999 Francois Boisvert
 * Copyright 1999, 2000 Juergen Schmied
 * Copyright 1999 Bertho A. Stultiens
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <limits.h>

static DWORD error_slot = TLS_OUT_OF_INDEXES;

BOOL WINAPI Comdlg32Initialize(HINSTANCE image, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) error_slot = TlsAlloc();
    else if (reason == DLL_PROCESS_DETACH && !reserved && error_slot != TLS_OUT_OF_INDEXES) {
        TlsFree(error_slot);
        error_slot = TLS_OUT_OF_INDEXES;
    }
    return TRUE;
}

/* Internal to the provider. Pass zero on ordinary dialog cancellation. */
void WINAPI COMDLG32_SetCommDlgExtendedError(DWORD error)
{
    if (error_slot != TLS_OUT_OF_INDEXES)
        TlsSetValue(error_slot, (void *)(ULONG_PTR)error);
}

DWORD WINAPI CommDlgExtendedError(void)
{
    return error_slot == TLS_OUT_OF_INDEXES ? 0 : (DWORD)(ULONG_PTR)TlsGetValue(error_slot);
}

short WINAPI GetFileTitleW(LPCWSTR file, LPWSTR buffer, WORD capacity)
{
    const WCHAR *name, *p;
    if (!file || (!buffer && capacity)) return -1;

    /* Wine's deterministic file title rather than a host Explorer display name. */
    for (p = name = file; *p; ++p) {
        if (*p == L'*' || *p == L'[' || *p == L']') return -1;
        if (*p == L'/' || *p == L'\\' || *p == L':') name = p + 1;
    }
    if (name == p || p - name >= SHRT_MAX) return -1;
    const size_t required = p - name + 1;
    /* Windows also supports measuring with a null buffer and zero capacity. */
    if (capacity < required) return (short)required;
    if ((ULONG_PTR)buffer > (ULONG_PTR)name &&
        (ULONG_PTR)buffer - (ULONG_PTR)name < required * sizeof(*name)) {
        for (size_t i = required; i--;) buffer[i] = name[i];
    } else {
        for (size_t i = 0; i < required; ++i) buffer[i] = name[i];
    }
    return 0;
}

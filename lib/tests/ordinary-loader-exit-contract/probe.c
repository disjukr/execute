/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

/* The control program owns both counters for its whole process lifetime. */
static volatile LONG *explicit_unloads;
static volatile LONG *process_end_unloads;

__declspec(dllexport) void WINAPI ObserveDetach(volatile LONG *explicit_count,
                                               volatile LONG *process_end_count)
{
    explicit_unloads = explicit_count;
    process_end_unloads = process_end_count;
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved)
{
    (void)module;
    if (reason == DLL_PROCESS_DETACH) {
        volatile LONG *count = reserved ? process_end_unloads : explicit_unloads;
        if (count) InterlockedIncrement(count);
    }
    return TRUE;
}

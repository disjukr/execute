/* SPDX-License-Identifier: LGPL-2.1-or-later */
#pragma once

#ifdef _WIN64
__declspec(dllimport) NTSTATUS WINAPI NtQueryPerformanceCounter(LARGE_INTEGER *,LARGE_INTEGER *);
#endif

/* Monotonic 100 ns units shared by relative timers and their clients. */
static ULONGLONG relative_timer_clock(void)
{
    LARGE_INTEGER now,frequency;
    NtQueryPerformanceCounter(&now,&frequency);
    return (now.QuadPart/frequency.QuadPart)*10000000ull+
        (now.QuadPart%frequency.QuadPart)*10000000ull/frequency.QuadPart;
}

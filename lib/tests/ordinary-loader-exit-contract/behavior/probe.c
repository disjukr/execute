/* SPDX-License-Identifier: GPL-2.0-or-later */
typedef int BOOL;
typedef unsigned long DWORD;
typedef void *HANDLE;

static volatile long *explicit_count;
static volatile long *process_end_count;

__declspec(dllexport) void ObserveDetach(volatile long *explicit_out,
                                         volatile long *process_end_out)
{
    explicit_count = explicit_out;
    process_end_count = process_end_out;
}

BOOL Entry(HANDLE instance, DWORD reason, void *reserved)
{
    (void)instance;
    if (reason == 0) { /* DLL_PROCESS_DETACH */
        volatile long *count = reserved ? process_end_count : explicit_count;
        if (count) __atomic_add_fetch(count, 1, __ATOMIC_SEQ_CST);
    }
    return 1;
}

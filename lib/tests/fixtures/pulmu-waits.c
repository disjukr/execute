/* SPDX-License-Identifier: MIT */
#include <windows.h>
#include "../../process/process-services.h"

/* The same private call used by the Windows thread pool dispatcher. */
unsigned GuiRequest(HWND, unsigned, unsigned, const void *);
static HANDLE never, signal, ready[4];
static DWORD slot;

__declspec(noinline) static unsigned hot(unsigned x) {
    volatile unsigned n = x;
    for (unsigned i = 0; i < 400000; ++i) n += 3;
    return n;
}

static ULONGLONG user_ticks(void) {
    FILETIME created, exited, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) return 0;
    return ((ULONGLONG)user.dwHighDateTime << 32) | user.dwLowDateTime;
}

static DWORD WINAPI waiter(void *arg) {
    const unsigned i = (unsigned)(ULONG_PTR)arg, timed = !(i & 1);
    const DWORD tid = GetCurrentThreadId();
    struct { DWORD object, pad; LONGLONG timeout; } pair = {
        (DWORD)(ULONG_PTR)(timed ? never : signal), 0, timed ? -18000000 : 0x7fffffffffffffffLL
    };
    if (!TlsSetValue(slot, &pair) || hot(7) != 1200007) return 11;
    const ULONGLONG before = user_ticks();
    ULONG64 cycles, after;
    if (!before || !QueryThreadCycleTime(GetCurrentThread(), &cycles) || !SetEvent(ready[i])) return 12;

    /* Two timeout replies and two notifications, all on different threads. */
    SetLastError(73);
    unsigned status;
    if (i < 2) status = GuiRequest(NULL, GUI_WAIT_PAIR, (unsigned)(ULONG_PTR)never, &pair);
    else if (timed) status = WaitForSingleObject(never, 1800);
    else status = WaitForSingleObjectEx(signal, INFINITE, FALSE);
    if (status != (timed ? WAIT_TIMEOUT : WAIT_OBJECT_0 + (i < 2)) || GetLastError() != 73) return 13;
    if (GetCurrentThreadId() != tid || TlsGetValue(slot) != &pair) return 14;
    if (user_ticks() < before || !QueryThreadCycleTime(GetCurrentThread(), &after) || after <= cycles) return 15;

    if (GuiRequest(NULL, GUI_WAIT_PAIR, (unsigned)(ULONG_PTR)ready[i], &pair) != WAIT_OBJECT_0) return 16;
    if (WaitForSingleObject(NULL, 1234) != WAIT_FAILED || GetLastError() != ERROR_INVALID_HANDLE) return 17;
    if (WaitForSingleObjectEx(never, 1, TRUE) != WAIT_TIMEOUT) return 18;
    return hot(42) - 1200000;
}

void start(void) {
    HANDLE threads[4];
    never = CreateEventW(NULL, TRUE, FALSE, NULL);
    signal = CreateEventW(NULL, TRUE, FALSE, NULL);
    slot = TlsAlloc();
    if (!never || !signal || slot == TLS_OUT_OF_INDEXES) ExitProcess(1);
    for (unsigned i = 0; i < 4; ++i) {
        ready[i] = CreateEventW(NULL, TRUE, FALSE, NULL);
        threads[i] = CreateThread(NULL, 0, waiter, (void *)(ULONG_PTR)i, 0, NULL);
        if (!ready[i] || !threads[i]) ExitProcess(2);
    }
    if (WaitForMultipleObjects(4, ready, TRUE, 30000) != WAIT_OBJECT_0) ExitProcess(3);
    Sleep(1800);
    if (!SetEvent(signal) || WaitForMultipleObjects(4, threads, TRUE, 30000) != WAIT_OBJECT_0) ExitProcess(4);
    for (unsigned i = 0; i < 4; ++i) {
        DWORD code;
        if (!GetExitCodeThread(threads[i], &code)) ExitProcess(5);
        if (code != 42) ExitProcess(code);
        if (!CloseHandle(threads[i]) || !CloseHandle(ready[i])) ExitProcess(6);
    }
    if (!CloseHandle(never) || !CloseHandle(signal) || !TlsFree(slot)) ExitProcess(7);
    ExitProcess(42);
}

/* SPDX-License-Identifier: MIT */
#include <windows.h>
#include "../../process/process-services.h"

/* The same private call used by the Windows thread pool dispatcher. */
unsigned GuiRequest(HWND, unsigned, unsigned, const void *);
static HANDLE never, signal, ready[4];
static HANDLE arrived, permits, guard;
static DWORD slot;
static volatile LONG resumed;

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

    /* A released worker must keep its old Wine thread identity. Use
       both kinds of waiting and acquire a recursive mutex on that ID. */
    if (!ReleaseSemaphore(arrived, 1, NULL)) return 19;
    if (WaitForSingleObjectEx(permits, 15000, i & 1) != WAIT_OBJECT_0) return 20;
    if (WaitForSingleObject(guard, 15000) != WAIT_OBJECT_0 ||
        WaitForSingleObjectEx(guard, 0, TRUE) != WAIT_OBJECT_0) return 21;
    ++resumed;
    if (!ReleaseMutex(guard) || !ReleaseMutex(guard)) return 22;
    return hot(42) - 1200000;
}

void start(void) {
    HANDLE threads[4];
    never = CreateEventW(NULL, TRUE, FALSE, NULL);
    signal = CreateEventW(NULL, TRUE, FALSE, NULL);
    arrived = CreateSemaphoreW(NULL, 0, 4, NULL);
    permits = CreateSemaphoreW(NULL, 0, 4, NULL);
    guard = CreateMutexW(NULL, FALSE, NULL);
    if (!arrived || !permits || !guard) ExitProcess(23);
    slot = TlsAlloc();
    if (!never || !signal || slot == TLS_OUT_OF_INDEXES) ExitProcess(1);
    for (unsigned i = 0; i < 4; ++i) {
        ready[i] = CreateEventW(NULL, TRUE, FALSE, NULL);
        threads[i] = CreateThread(NULL, 0, waiter, (void *)(ULONG_PTR)i, 0, NULL);
        if (!ready[i] || !threads[i]) ExitProcess(2);
    }
    if (WaitForMultipleObjects(4, ready, TRUE, 30000) != WAIT_OBJECT_0) ExitProcess(3);
    Sleep(1800);
    if (!SetEvent(signal)) ExitProcess(4);
    for (unsigned i = 0; i < 4; ++i)
        if (WaitForSingleObjectEx(arrived, 15000, TRUE) != WAIT_OBJECT_0) ExitProcess(24);
    LONG prior = -1;
    if (!ReleaseSemaphore(permits, 4, &prior) || prior != 0) ExitProcess(25);
    if (WaitForMultipleObjects(4, threads, TRUE, 30000) != WAIT_OBJECT_0) ExitProcess(26);
    for (unsigned i = 0; i < 4; ++i) {
        DWORD code;
        if (!GetExitCodeThread(threads[i], &code)) ExitProcess(5);
        if (code != 42) ExitProcess(code);
        if (!CloseHandle(threads[i]) || !CloseHandle(ready[i])) ExitProcess(6);
    }
    if (resumed != 4 || WaitForSingleObject(permits, 0) != WAIT_TIMEOUT) ExitProcess(27);
    if (!ReleaseSemaphore(permits, 2, &prior) || prior != 0 ||
        !ReleaseSemaphore(permits, 2, &prior) || prior != 2) ExitProcess(28);
    if (ReleaseSemaphore(permits, 1, NULL) || GetLastError() != ERROR_TOO_MANY_POSTS) ExitProcess(29);
    if (ReleaseMutex(guard) || GetLastError() != ERROR_NOT_OWNER) ExitProcess(30);
    if (!CloseHandle(permits) || !CloseHandle(arrived) || !CloseHandle(guard)) ExitProcess(31);
    if (!CloseHandle(never) || !CloseHandle(signal) || !TlsFree(slot)) ExitProcess(7);
    ExitProcess(42);
}

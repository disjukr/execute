/* SPDX-License-Identifier: MIT */
// The two workers must agree about the guest lock and its protected
// data across waits. Shared waiters have no bit in Wine's SRW word.
#include <windows.h>

static SRWLOCK lock = SRWLOCK_INIT;
static volatile unsigned value;
static HANDLE ready;

static void increment(void) {
    for (unsigned i = 0; i < 4096; ++i) {
        AcquireSRWLockExclusive(&lock);
        ++value;
        ReleaseSRWLockExclusive(&lock);
    }
}

static DWORD WINAPI worker(void *shared) {
    if (TryAcquireSRWLockExclusive(&lock)) return 1;
    if (shared && TryAcquireSRWLockShared(&lock)) return 2;
    if (!SetEvent(ready)) return 3;
    if (shared) AcquireSRWLockShared(&lock);
    else AcquireSRWLockExclusive(&lock);
    unsigned seen = value;
    if (shared) ReleaseSRWLockShared(&lock);
    else ReleaseSRWLockExclusive(&lock);
    if (seen < 42) return 4;
    increment();
    return 42;
}

void start(void) {
    ready = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!ready) ExitProcess(5);
    for (unsigned i = 0; i < 2; ++i) {
        value = 0;
        if (i) AcquireSRWLockExclusive(&lock);
        else AcquireSRWLockShared(&lock);
        HANDLE t = CreateThread(NULL, 0, worker, i ? &lock : NULL, 0, NULL);
        if (!t || WaitForSingleObject(ready, INFINITE) != WAIT_OBJECT_0) ExitProcess(6);
        value = 42;
        if (i) ReleaseSRWLockExclusive(&lock);
        else ReleaseSRWLockShared(&lock);
        increment();
        DWORD code;
        if (WaitForSingleObject(t, INFINITE) != WAIT_OBJECT_0 ||
            !GetExitCodeThread(t, &code) || code != 42 || !CloseHandle(t)) ExitProcess(7);
        if (value != 42 + 8192) ExitProcess(8);
    }
    ExitProcess(CloseHandle(ready) ? 42 : 9);
}

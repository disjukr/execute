/* SPDX-License-Identifier: MIT */
#include <windows.h>

extern unsigned sum(void);
extern volatile unsigned char answer[];

static DWORD WINAPI worker(void *unused) {
    return sum();
}

void start_threads(void) {
    // The second CPU subscribes to the same compiled function as the first.
    for (unsigned i = 0; i != 2; ++i) {
        HANDLE t = CreateThread(NULL, 0, worker, NULL, 0, NULL);
        DWORD code = 0;
        if (!t || WaitForSingleObject(t, INFINITE) != WAIT_OBJECT_0 ||
            !GetExitCodeThread(t, &code) || code != 42 || !CloseHandle(t))
            ExitProcess(1);
    }
    if (sum() != 42) ExitProcess(2);

    // Change a reachable byte before the loop's own decoded block. A stale
    // function would return 42 even if the block JIT correctly invalidated.
    DWORD prot;
    if (!VirtualProtect((void *)answer, 5, PAGE_EXECUTE_READWRITE, &prot))
        ExitProcess(3);
    answer[1] = 43;
    if (!VirtualProtect((void *)answer, 5, prot, &prot) ||
        !FlushInstructionCache(GetCurrentProcess(), (void *)answer, 5))
        ExitProcess(4);
    ExitProcess(sum() == 43 ? 42 : 5);
}

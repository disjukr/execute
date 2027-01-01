/* SPDX-License-Identifier: MIT */
#include <windows.h>

// A mapping writer must be able to take its lease from running readers.
// The low two bytes of the read stay on the first page throughout.
struct __attribute__((packed)) span { DWORD value; };
enum { rounds = 8 };
static volatile BYTE *pages;
static volatile LONG published;

static DWORD WINAPI reader(void *ack) {
    LONG seen = 0;
    while (seen != rounds) {
        for (unsigned i = 0; i < 128; ++i)
            if (((volatile struct span *)(pages + 4094))->value != 0x8a19bc77)
                ExitProcess(10);
        LONG next = InterlockedCompareExchange(&published, 0, 0);
        if (next == seen) continue;
        // The writer holds this byte stable until both readers acknowledge.
        if (next != seen + 1 || pages[8191] != next) ExitProcess(11);
        seen = next;
        if (!SetEvent(ack)) ExitProcess(12);
    }
    return 42;
}

static void protect(DWORD from, DWORD to) {
    DWORD old;
    if (!VirtualProtect((void *)(pages + 4096), 4096, to, &old) || old != from)
        ExitProcess(20);
}

void start(void) {
    HANDLE threads[2], ack[2];
    pages = VirtualAlloc(NULL, 8192, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!pages) ExitProcess(1);
    ((volatile struct span *)(pages + 4094))->value = 0x8a19bc77;
    for (unsigned i = 0; i < 2; ++i) {
        ack[i] = CreateEventW(NULL, FALSE, FALSE, NULL);
        if (!ack[i]) ExitProcess(2);
        threads[i] = CreateThread(NULL, 0, reader, ack[i], 0, NULL);
        if (!threads[i]) ExitProcess(3);
    }
    for (LONG n = 1; n <= rounds; ++n) {
        pages[8191] = (BYTE)n;
        protect(PAGE_READWRITE, PAGE_READONLY);
        InterlockedExchange(&published, n);
        for (unsigned j = 0; j < 7; ++j) {
            protect(PAGE_READONLY, PAGE_READWRITE);
            protect(PAGE_READWRITE, PAGE_READONLY);
        }
        for (unsigned i = 0; i < 2; ++i)
            if (WaitForSingleObject(ack[i], 30000) != WAIT_OBJECT_0) ExitProcess(4);
        protect(PAGE_READONLY, PAGE_READWRITE);
    }
    for (unsigned i = 0; i < 2; ++i) {
        DWORD code;
        if (WaitForSingleObject(threads[i], 30000) != WAIT_OBJECT_0 ||
            !GetExitCodeThread(threads[i], &code) || code != 42 ||
            !CloseHandle(threads[i]) || !CloseHandle(ack[i])) ExitProcess(5);
    }
    ExitProcess(VirtualFree((void *)pages, 0, MEM_RELEASE) ? 42 : 6);
}

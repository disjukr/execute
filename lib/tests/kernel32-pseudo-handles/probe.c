#include <windows.h>

__declspec(dllimport) LONG WINAPI NtQueryInformationProcess(HANDLE, DWORD, void *, DWORD, DWORD *);
__declspec(dllimport) LONG WINAPI NtQueryInformationThread(HANDLE, DWORD, void *, DWORD, DWORD *);
__declspec(dllimport) LONG WINAPI NtDuplicateObject(HANDLE, HANDLE, HANDLE, HANDLE *, DWORD, DWORD, DWORD);
__declspec(dllimport) LONG WINAPI NtWaitForSingleObject(HANDLE, BOOLEAN, const LONGLONG *);
__declspec(dllimport) LONG WINAPI NtClose(HANDLE);

struct thread_info {
    LONG status;
    unsigned reserved;
    void *teb;
    ULONG_PTR pid, tid, mask;
    LONG priority, base_priority;
};
_Static_assert(sizeof(struct thread_info) == 48, "AMD64 THREAD_BASIC_INFORMATION");

static BOOL read_identity(DWORD *cookie, DWORD pid, DWORD tid)
{
    struct thread_info info = {0};
    DWORD count = 0;
    HANDLE process = GetCurrentProcess(), thread = GetCurrentThread();
    if (NtQueryInformationProcess(process, 36, cookie, sizeof(*cookie), &count) ||
        count != sizeof(*cookie) || !*cookie) return FALSE;
    if (NtQueryInformationThread(thread, 0, &info, sizeof(info), &count) ||
        count != sizeof(info) || info.status != 0x103 || !info.teb ||
        info.pid != pid || info.tid != tid) return FALSE;
    if (NtQueryInformationThread(process, 0, &info, sizeof(info), NULL) !=
            (LONG)0xc0000008 || NtQueryInformationProcess(thread, 36, cookie, sizeof(*cookie), NULL) !=
            (LONG)0xc0000008) return FALSE;
    return TRUE;
}

struct expected { DWORD process, parent, cookie; };

static DWORD WINAPI worker(void *opaque)
{
    const struct expected *initial = opaque;
    DWORD tid = GetCurrentThreadId(), cookie = 0;
    if (tid == initial->parent || GetCurrentProcessId() != initial->process ||
        !read_identity(&cookie, initial->process, tid) || cookie != initial->cookie)
        return 3;
    HANDLE copy = NULL, second = NULL;
    const LONGLONG zero = 0;
    if (NtDuplicateObject(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(),
                          &copy, 0, 0, DUPLICATE_SAME_ACCESS) ||
        !copy || copy == GetCurrentThread() ||
        NtDuplicateObject(GetCurrentProcess(), copy, GetCurrentProcess(),
                          &second, 0, 0, DUPLICATE_SAME_ACCESS) ||
        !second || second == copy || NtClose(copy) ||
        NtWaitForSingleObject(second, FALSE, &zero) != WAIT_TIMEOUT || NtClose(second))
        return 4;
    return 42;
}

void start(void)
{
    struct expected initial = { GetCurrentProcessId(), GetCurrentThreadId(), 0 };
    if (!read_identity(&initial.cookie, initial.process, initial.parent)) ExitProcess(1);
    if (GetCommandLineW()[0] != L'W') ExitProcess(42);
    DWORD code = 0;
    HANDLE thread = CreateThread(NULL, 0, worker, &initial, 0, NULL);
    if (!thread || WaitForSingleObject(thread, 30000) != WAIT_OBJECT_0 ||
        !GetExitCodeThread(thread, &code) || code != 42 || !CloseHandle(thread))
        ExitProcess(2);
    ExitProcess(42);
}

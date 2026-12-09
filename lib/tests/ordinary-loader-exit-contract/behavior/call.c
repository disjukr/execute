/* SPDX-License-Identifier: GPL-2.0-or-later */
typedef unsigned short WCHAR;
typedef unsigned long DWORD;
typedef void *HANDLE;
typedef HANDLE HMODULE;
typedef DWORD (*thread_function)(void *);
typedef void (*observe_detach_fn)(volatile long *, volatile long *);

#define IMPORT __declspec(dllimport)
IMPORT DWORD GetCurrentProcessId(void);
IMPORT const WCHAR *GetCommandLineW(void);
IMPORT HMODULE LoadLibraryW(const WCHAR *);
IMPORT HMODULE GetModuleHandleW(const WCHAR *);
IMPORT void *GetProcAddress(HMODULE, const char *);
IMPORT HANDLE CreateThread(void *, unsigned long long, thread_function, void *, DWORD, DWORD *);
IMPORT DWORD WaitForSingleObject(HANDLE, DWORD);
IMPORT int GetExitCodeThread(HANDLE, DWORD *);
IMPORT int CloseHandle(HANDLE);
IMPORT __attribute__((noreturn)) void ExitProcess(DWORD);
IMPORT int _cputs(const char *);

#ifdef COMBINED
IMPORT void FreeLibraryAndExitThread(HMODULE, DWORD);
#else
IMPORT void ExitThread(DWORD);
#endif

static const WCHAR dll[] = u"exit-behavior.dll";
static volatile long explicit_detach, process_end_detach, resumed, prepared;

typedef struct Arguments { HMODULE transferred_reference; DWORD code; } Arguments;

static long read_counter(const volatile long *p)
{
    return __atomic_load_n(p, __ATOMIC_SEQ_CST);
}

static DWORD worker(void *opaque)
{
    const Arguments *args = opaque;
    const HMODULE own_reference = args->transferred_reference
        ? args->transferred_reference : LoadLibraryW(dll);
    if (!own_reference) return 19;
    observe_detach_fn observe = (observe_detach_fn)GetProcAddress(own_reference, "ObserveDetach");
    if (!observe) return 20;
    observe(&explicit_detach, &process_end_detach);
    __atomic_add_fetch(&prepared, 1, __ATOMIC_SEQ_CST);
#ifdef COMBINED
    FreeLibraryAndExitThread(own_reference, args->code);
#else
    ExitThread(args->code);
#endif
    /* This continuation is in the control EXE, not in the test DLL. */
    __atomic_add_fetch(&resumed, 1, __ATOMIC_SEQ_CST);
    return 21;
}

#define CHECK(predicate, code, message) \
    do { if (!(predicate)) { _cputs("failure:" message "\n"); ExitProcess(code); } } while (0)

static void join_owned_worker(HMODULE transferred_reference, DWORD expected_code)
{
    Arguments args = {transferred_reference, expected_code};
    const HANDLE thread = CreateThread(0, 0, worker, &args, 0, 0);
    CHECK(thread, 60, "create-thread");
    CHECK(WaitForSingleObject(thread, 10000) == 0, 61, "join");
    DWORD code = 0;
    CHECK(GetExitCodeThread(thread, &code) && code == expected_code, 62, "thread-exit-code");
    CHECK(CloseHandle(thread), 63, "close-thread");
    CHECK(!read_counter(&resumed), 64, "caller-resumed");
    CHECK(!read_counter(&process_end_detach), 65, "unexpected-process-end");
}

void Start(void)
{
    const WCHAR *mode = GetCommandLineW();
    const DWORD pid = GetCurrentProcessId();
    CHECK(mode && mode[0] && !mode[1] && pid, 66, "run-mode");
    CHECK(!GetModuleHandleW(dll), 67, "unexpected-initial-load");
#ifdef COMBINED
    CHECK(*mode == 'R' || *mode == 'F', 68, "combined-mode");
    if (*mode == 'R') {
        HMODULE owner = LoadLibraryW(dll);
        CHECK(owner, 69, "owner-load");
        join_owned_worker(0, 0xf13579bdu);
        CHECK(read_counter(&prepared) == 1, 70, "worker-not-prepared");
        CHECK(!read_counter(&explicit_detach) && GetModuleHandleW(dll) == owner, 71, "owner-reference-lost");
        _cputs("retained:worker-joined-owner-still-mapped\n");
        /* The control transfers its counted reference to the cleanup thread;
           neither the borrowed name handle nor any DLL code is used after that. */
        join_owned_worker(owner, 0x31415926u);
        CHECK(read_counter(&prepared) == 2, 72, "cleanup-not-prepared");
        CHECK(!GetModuleHandleW(dll) && read_counter(&explicit_detach) == 1, 73, "owner-release-lifetime");
        _cputs("retained:cleanup-joined-explicit-detach-once\n");
    } else {
        join_owned_worker(0, 0x1234cdefu);
        CHECK(read_counter(&prepared) == 1, 74, "worker-not-prepared");
        CHECK(!GetModuleHandleW(dll) && read_counter(&explicit_detach) == 1, 75, "final-release-lifetime");
        _cputs("final:worker-joined-explicit-detach-once\n");
    }
#else
    CHECK(*mode == 'C', 76, "control-mode");
    join_owned_worker(0, 0x1234cdefu);
    CHECK(read_counter(&prepared) == 1, 77, "worker-not-prepared");
    CHECK(GetModuleHandleW(dll) && !read_counter(&explicit_detach), 78, "exit-thread-changed-reference");
    _cputs("control:worker-joined-without-releasing-reference\n");
#endif
    CHECK(GetCurrentProcessId() == pid, 79, "control-pid-changed");
    _cputs("control:survived\n");
    ExitProcess(42);
}

/* SPDX-License-Identifier: GPL-2.0-or-later */
typedef unsigned short WCHAR;
typedef unsigned long DWORD;
typedef void *HANDLE;
typedef HANDLE HMODULE;
typedef DWORD (*thread_function)(void *);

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

typedef struct Events {
    volatile long count;
    volatile long event[2];
    volatile long shutdown;
} Events;
typedef void (*observe_fn)(Events *);
typedef int (*value_fn)(void);
static Events events;
static volatile long prepared, resumed;
static const WCHAR root[] = u"dependent-a.dll", dependency[] = u"dependency-b.dll";

#define CHECK(predicate, code, message) \
    do { if (!(predicate)) { _cputs("failure:" message "\n"); ExitProcess(code); } } while (0)

static long read_counter(const volatile long *value)
{
    return __atomic_load_n(value, __ATOMIC_SEQ_CST);
}

typedef struct WorkerArgs { HMODULE transferred; DWORD result; } WorkerArgs;
static DWORD worker(void *opaque)
{
    const WorkerArgs *args = opaque;
    if (!args->transferred) return 19;
    __atomic_add_fetch(&prepared, 1, __ATOMIC_SEQ_CST);
#ifdef COMBINED
    FreeLibraryAndExitThread(args->transferred, args->result);
#else
    ExitThread(args->result);
#endif
    __atomic_add_fetch(&resumed, 1, __ATOMIC_SEQ_CST);
    return 20;
}

static void join_owner(HMODULE transferred, DWORD expected, long runs)
{
    WorkerArgs args = {transferred, expected};
    HANDLE handle = CreateThread(0, 0, worker, &args, 0, 0);
    CHECK(handle, 60, "create-thread");
    CHECK(WaitForSingleObject(handle, 10000) == 0, 61, "wait-worker");
    DWORD code = 0;
    CHECK(GetExitCodeThread(handle, &code) && code == expected, 62, "worker-result");
    CHECK(CloseHandle(handle), 63, "close-worker");
    CHECK(read_counter(&prepared) == runs && !read_counter(&resumed) && !read_counter(&events.shutdown),
        64, "worker-ownership");
}

void Start(void)
{
    DWORD pid = GetCurrentProcessId();
    const WCHAR *command = GetCommandLineW();
    CHECK(pid && command && command[0] && !command[1], 65, "command");
#ifdef COMBINED
    CHECK(*command == 'R' || *command == 'F', 66, "candidate-mode");
#else
    CHECK(*command == 'C', 66, "stock-mode");
#endif
    CHECK(!GetModuleHandleW(root) && !GetModuleHandleW(dependency), 67, "initial-visibility");
    HMODULE a = LoadLibraryW(root);
    HMODULE b = GetModuleHandleW(dependency); /* observation, not referred to as owned */
    CHECK(a && b && a != b && GetModuleHandleW(root) == a, 68, "dependency-load");
    value_fn a_value = (value_fn)GetProcAddress(a, "RootValue");
    value_fn b_value = (value_fn)GetProcAddress(b, "DependencyValue");
    observe_fn observe_a = (observe_fn)GetProcAddress(a, "ObserveEvents");
    observe_fn observe_b = (observe_fn)GetProcAddress(b, "ObserveEvents");
    CHECK(a_value && b_value && observe_a && observe_b, 69, "imports");
    CHECK(a_value() == 73 && b_value() == 37, 70, "attach-order");
    observe_a(&events);
    observe_b(&events);
    _cputs("dependency:attached-before-root\n");
#ifdef COMBINED
    HMODULE independent = *command == 'R' ? LoadLibraryW(dependency) : 0;
    CHECK(*command != 'R' || independent == b, 71, "independent-dependency-reference");
    join_owner(a, 0xf13579bdu, 1);
    CHECK(!GetModuleHandleW(root) && read_counter(&events.event[0]) == 1, 72, "root-detach");
    if (independent) {
        CHECK(GetModuleHandleW(dependency) == independent && read_counter(&events.count) == 1 &&
              b_value() == 37, 73, "dependency-still-retained");
        _cputs("retained:only-root-detached-dependency-callable\n");
        join_owner(independent, 0x31ac5926u, 2);
    }
    CHECK(!GetModuleHandleW(dependency) && read_counter(&events.count) == 2 &&
          read_counter(&events.event[1]) == 2, 74, "dependency-final-detach");
    _cputs(independent ? "retained:cleanup-detached-dependency-once\n" :
          "cascade:root-then-dependency-detached-once\n");
#else
    join_owner(a, 0x92ac1234u, 1);
    CHECK(GetModuleHandleW(root) == a && GetModuleHandleW(dependency) == b &&
          a_value() == 73 && b_value() == 37 && !read_counter(&events.count), 75, "stock-references");
    _cputs("stock:thread-exit-retained-both\n");
#endif
    CHECK(GetCurrentProcessId() == pid, 76, "owning-process");
    _cputs("control:survived\n");
    ExitProcess(42);
}

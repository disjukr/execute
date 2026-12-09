/* SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

static const wchar_t dll_name[] = L"execute-native-exit-probe.dll";
static wchar_t dll_path[32768];
static volatile LONG explicit_unloads;
static volatile LONG process_end_unloads;
static volatile LONG resumed;

typedef void (WINAPI *observe_detach_fn)(volatile LONG *, volatile LONG *);
/* No noreturn attribute: the ordinary caller continuation stays in the test. */
typedef void (WINAPI *release_exit_fn)(HMODULE, DWORD);
static release_exit_fn release_exit;
static DWORD requested_code;

static LONG load_counter(volatile LONG *count)
{
    return InterlockedCompareExchange(count, 0, 0);
}

static DWORD WINAPI worker(void *unused)
{
    (void)unused;
    HMODULE owned = LoadLibraryW(dll_path);
    if (!owned) return 11;
    observe_detach_fn observe = (observe_detach_fn)GetProcAddress(owned, "ObserveDetach");
    if (!observe) {
        FreeLibrary(owned);
        return 12;
    }
    observe(&explicit_unloads, &process_end_unloads);
    release_exit(owned, requested_code);
    /* This code belongs to the control EXE, never to the unloading DLL. */
    InterlockedIncrement(&resumed);
    return 13;
}

#define COUNT(array) (sizeof(array) / sizeof((array)[0]))
#define REQUIRE(condition) do { \
    if (!(condition)) { fprintf(stderr, "line %d: %s\n", __LINE__, #condition); return 1; } \
} while (0)

int main(int argc, char **argv)
{
    REQUIRE(argc == 2 && (!strcmp(argv[1], "retained") || !strcmp(argv[1], "final")));
    const BOOL retained = !strcmp(argv[1], "retained");
    const DWORD len = GetModuleFileNameW(NULL, dll_path, COUNT(dll_path));
    REQUIRE(len > 0 && len < COUNT(dll_path));
    wchar_t *leaf = wcsrchr(dll_path, L'\\');
    REQUIRE(leaf && (size_t)(leaf + 1 - dll_path) + COUNT(dll_name) <= COUNT(dll_path));
    memcpy(leaf + 1, dll_name, sizeof dll_name);
    REQUIRE(!GetModuleHandleW(dll_name));

    HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    REQUIRE(kernel32);
    release_exit = (release_exit_fn)GetProcAddress(kernel32, "FreeLibraryAndExitThread");
    REQUIRE(release_exit);
    HMODULE owner = retained ? LoadLibraryW(dll_path) : NULL;
    REQUIRE(!retained || owner);
    REQUIRE(load_counter(&explicit_unloads) == 0);

    requested_code = retained ? 0xf13579bdu : 0x1234cdefu;
    HANDLE thread = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    REQUIRE(thread);
    REQUIRE(WaitForSingleObject(thread, 8000) == WAIT_OBJECT_0);
    DWORD code = STILL_ACTIVE;
    REQUIRE(GetExitCodeThread(thread, &code));
    REQUIRE(CloseHandle(thread));
    REQUIRE(code == requested_code);
    REQUIRE(load_counter(&resumed) == 0);
    REQUIRE(load_counter(&process_end_unloads) == 0);

    const LONG detach_after_worker = load_counter(&explicit_unloads);
    if (retained) {
        REQUIRE(detach_after_worker == 0);
        REQUIRE(GetModuleHandleW(dll_name) == owner);
        REQUIRE(GetProcAddress(owner, "ObserveDetach"));
        REQUIRE(FreeLibrary(owner));
    } else {
        REQUIRE(detach_after_worker == 1);
    }
    REQUIRE(!GetModuleHandleW(dll_name));
    const LONG final_detach = load_counter(&explicit_unloads);
    REQUIRE(final_detach == 1);
    REQUIRE(load_counter(&process_end_unloads) == 0);
    printf("%s: exit=0x%08lx resumed=0 detach-after-worker=%ld final-detach=%ld control-alive=1\n",
           argv[1], (unsigned long)code, (long)detach_after_worker, (long)final_detach);
    return 0;
}

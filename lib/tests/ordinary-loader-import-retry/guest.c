/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

__declspec(dllimport) int _cputs(const char *);
typedef DWORD (*observe_retry)(void);
typedef void (*remember_owner)(DWORD);
static const WCHAR root_path[] = L"C:\\Fixture\\retry-root.dll";
static const WCHAR dependency_path[] = L"C:\\Fixture\\retry-child.dll";
static const WCHAR root_name[] = L"retry-root.dll";
static const WCHAR dependency_name[] = L"retry-child.dll";

static void report(const char *label, DWORD value)
{
    char line[48];
    unsigned i = 0;
    while (label[i]) { line[i] = label[i]; ++i; }
    for (unsigned n = 0; n < 8; ++n)
        line[i++] = "0123456789abcdef"[(value >> (28 - n * 4)) & 15];
    line[i++] = '\n';
    line[i] = 0;
    _cputs(line);
}

static BOOL inspect_success(HMODULE root)
{
    if (!root || GetModuleHandleW(root_name) != root || !GetModuleHandleW(dependency_name)) return FALSE;
    observe_retry observe = (observe_retry)GetProcAddress(root, "ObserveRetry");
    const DWORD value = observe ? observe() : 0;
    report("observe:", value);
    return value == 0x58453231;
}

static void inspect_preloaded_owner(void)
{
    const HMODULE owner = LoadLibraryW(dependency_path);
    if (!owner || GetModuleHandleW(dependency_name) != owner) ExitProcess(22);

    observe_retry value = (observe_retry)GetProcAddress(owner, "AnotherValue");
    const remember_owner remember = (remember_owner)GetProcAddress(owner, "RememberOwner");
    const DWORD before = value ? value() : 0;
    report("owner-before:", before);
    if (!remember || before != 0x58453231) ExitProcess(23);
    remember(0x4f574e52);

    SetLastError(0);
    const HMODULE root = LoadLibraryW(root_path);
    const DWORD error = GetLastError();
    report("first-loaded:", !!root);
    report("first-error:", error);
    if (root || error != ERROR_PROC_NOT_FOUND) ExitProcess(24);

    const BOOL root_visible = !!GetModuleHandleW(root_name);
    const BOOL same_child = GetModuleHandleW(dependency_name) == owner;
    report("failed-root-visible:", root_visible);
    report("same-child-owner:", same_child);
    if (!same_child) ExitProcess(25);

    /* Call through the previously acquired B owner, never a failed result. */
    value = (observe_retry)GetProcAddress(owner, "AnotherValue");
    const DWORD after = value ? value() : 0;
    report("owner-after:", after);
    if (after != 0x4f574e52) ExitProcess(26);
    ExitProcess(root_visible ? 44 : 42);
}

void Start(void)
{
    const WCHAR mode = *GetCommandLineW();
    if (GetModuleHandleW(root_name) || GetModuleHandleW(dependency_name)) ExitProcess(18);
    if (mode == L'P') inspect_preloaded_owner();
    SetLastError(0);
    HMODULE root = LoadLibraryW(root_path);
    const DWORD first_error = GetLastError();
    report("first-loaded:", !!root);
    report("first-error:", first_error);
    if (mode != L'R') ExitProcess(inspect_success(root) ? 42 : 19);
    if (root || first_error != ERROR_PROC_NOT_FOUND) ExitProcess(20);

    /* Borrowed name results only: never use failure-path handles for calls or releases. */
    const BOOL root_visible = !!GetModuleHandleW(root_name);
    const BOOL child_visible = !!GetModuleHandleW(dependency_name);
    report("failed-root-visible:", root_visible);
    report("failed-child-visible:", child_visible);

    SetLastError(0);
    root = LoadLibraryW(root_path);
    const DWORD retry_error = GetLastError();
    report("retry-loaded:", !!root);
    report("retry-error:", retry_error);
    if (!root) ExitProcess(43);
    ExitProcess(inspect_success(root) && !root_visible && !child_visible ? 42 : 21);
}

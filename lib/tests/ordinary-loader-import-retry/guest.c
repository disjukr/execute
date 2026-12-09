/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

__declspec(dllimport) int _cputs(const char *);
typedef DWORD (*observe_retry)(void);
static const WCHAR root_path[] = L"C:\\Fixture\\retry-root.dll";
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

void Start(void)
{
    const BOOL retry = *GetCommandLineW() == L'R';
    if (GetModuleHandleW(root_name) || GetModuleHandleW(dependency_name)) ExitProcess(18);
    SetLastError(0);
    HMODULE root = LoadLibraryW(root_path);
    const DWORD first_error = GetLastError();
    report("first-loaded:", !!root);
    report("first-error:", first_error);
    if (!retry) ExitProcess(inspect_success(root) ? 42 : 19);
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

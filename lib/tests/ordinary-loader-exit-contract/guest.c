/* SPDX-License-Identifier: GPL-2.0-or-later */
typedef void *HMODULE;
typedef unsigned long DWORD;

__declspec(dllimport) HMODULE GetModuleHandleW(const unsigned short *);
__declspec(dllimport) __attribute__((noreturn)) void ExitProcess(DWORD);
#ifdef CHECK_COMBINED_EXPORT
__declspec(dllimport) void FreeLibraryAndExitThread(HMODULE, DWORD);
#endif

void Start(void)
{
    if (!GetModuleHandleW(0)) ExitProcess(40);
#ifdef CHECK_COMBINED_EXPORT
    /* Keep the eager IAT entry without invoking the API with an invalid handle. */
    void (*volatile bound)(HMODULE, DWORD) = FreeLibraryAndExitThread;
    if (!bound) ExitProcess(41);
#endif
    ExitProcess(42);
}

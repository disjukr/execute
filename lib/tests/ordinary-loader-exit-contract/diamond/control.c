/* SPDX-License-Identifier: GPL-2.0-or-later */
typedef unsigned short WCHAR;
typedef unsigned long DWORD;
typedef void *HMODULE;
typedef int (*int_fn)(void);
#define IMPORT __declspec(dllimport)
IMPORT HMODULE LoadLibraryW(const WCHAR *);
IMPORT HMODULE GetModuleHandleW(const WCHAR *);
IMPORT void *GetProcAddress(HMODULE, const char *);
IMPORT __attribute__((noreturn)) void ExitProcess(DWORD);
IMPORT int _cputs(const char *);

#define CHECK(predicate, code, message) \
    do { if (!(predicate)) { _cputs("failure:" message "\n"); ExitProcess(code); } } while (0)

void Start(void)
{
    CHECK(!GetModuleHandleW(u"diamond-a.dll") && !GetModuleHandleW(u"diamond-b.dll") &&
          !GetModuleHandleW(u"diamond-c.dll") && !GetModuleHandleW(u"diamond-d.dll"), 60, "initial");
    HMODULE a = LoadLibraryW(u"diamond-a.dll");
    HMODULE b = GetModuleHandleW(u"diamond-b.dll");
    HMODULE c = GetModuleHandleW(u"diamond-c.dll");
    HMODULE d = GetModuleHandleW(u"diamond-d.dll");
    CHECK(a && b && c && d && a != b && a != c && a != d && b != c && b != d && c != d, 61, "graph");
    int_fn step = (int_fn)GetProcAddress(a, "DiamondRootStep");
    int_fn count = (int_fn)GetProcAddress(d, "DiamondDAttachCount");
    CHECK(step && count && count() == 1, 62, "leaf-attach-once");
    /* Cross both static import branches twice. Distinct leaf instances would
       give two independent sequences, not 1,2 then 3,4. */
    CHECK(step() == 102 && step() == 304 && count() == 1, 63, "shared-service");
    _cputs("diamond:leaf-before-branches-before-root\n");
    _cputs("diamond:one-leaf-attach-one-shared-ticket-sequence\n");
    ExitProcess(42);
}

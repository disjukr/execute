#include <windows.h>

#ifdef BUILD_TARGET
int WINAPI LookupValue(void) { return 42; }
int WINAPI LookupOrdinal(void) { return 23; }
#else
__declspec(dllimport) int WINAPI LookupValue(void);
typedef int (WINAPI *lookup_fn)(void);
typedef HANDLE (WINAPI *heap_fn)(void);

static BOOL same(const WCHAR *a, const WCHAR *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

void start(void)
{
    static const WCHAR image[] = L"C:\\ExecuteFixture\\module-lookup.exe";
    static const WCHAR target[] = L"module-lookup-target.dll";
    WCHAR name[128] = {0};
    HMODULE process = GetModuleHandleW(NULL);
    HMODULE dll = GetModuleHandleW(target);
    if (!process || !dll || process == dll || LookupValue() != 42 ||
        GetModuleHandleW(L"MODULE-LOOKUP-TARGET.DLL") != dll) ExitProcess(1);
    if (GetModuleFileNameW(NULL, name, 128) != sizeof(image)/sizeof(*image) - 1 ||
        !same(name, image)) ExitProcess(2);
    if (GetModuleFileNameW(process, name, 128) != sizeof(image)/sizeof(*image) - 1 ||
        !same(name, image)) ExitProcess(3);
    DWORD length = GetModuleFileNameW(dll, name, 128);
    const DWORD base_length = sizeof(target)/sizeof(*target) - 1;
    if (length < base_length || length >= 128 || !same(name + length - base_length, target))
        ExitProcess(4);

    name[4] = L'Z';
    if (GetModuleFileNameW(process, name, 4) != 4 || name[0] != L'C' ||
        name[1] != L':' || name[2] != L'\\' || name[3] || name[4] != L'Z' ||
        GetLastError() != ERROR_INSUFFICIENT_BUFFER) ExitProcess(5);
    if (GetModuleHandleW(L"missing-module-lookup-target.dll") ||
        GetLastError() != ERROR_MOD_NOT_FOUND) ExitProcess(6);

    lookup_fn by_name = (lookup_fn)GetProcAddress(dll, "LookupValue");
    lookup_fn by_ordinal = (lookup_fn)GetProcAddress(dll, MAKEINTRESOURCEA(23));
    heap_fn forward = (heap_fn)GetProcAddress(dll, "ForwardHeap");
    if (!by_name || !by_ordinal || by_name() != 42 || by_ordinal() != 23 ||
        !forward || forward() != GetProcessHeap()) ExitProcess(7);
    if (GetProcAddress(dll, "LookupOrdinal") || GetLastError() != ERROR_PROC_NOT_FOUND)
        ExitProcess(8);

    ExitProcess(42);
}
#endif

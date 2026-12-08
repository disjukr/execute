#include <stddef.h>
typedef unsigned long ULONG;
typedef unsigned short USHORT;
__declspec(dllimport) void *__stdcall GetModuleHandleW(const wchar_t *);
__declspec(dllimport) void *__stdcall GetProcAddress(void *, const char *);
__declspec(dllimport) void *__stdcall RtlImageNtHeader(void *);
__declspec(dllimport) void *__stdcall RtlImageDirectoryEntryToData(void *, int, USHORT, ULONG *);
__declspec(dllimport) void *__stdcall RtlImageRvaToSection(const void *, void *, ULONG);
__declspec(dllimport) void *__stdcall RtlImageRvaToVa(const void *, void *, ULONG, void **);
__declspec(dllimport) void *__stdcall RtlFindExportedRoutineByName(void *, const char *);
__declspec(dllimport) void __stdcall ExitProcess(unsigned);

void start(void)
{
    unsigned char *module = GetModuleHandleW(L"kernel32.dll");
    unsigned char *nt = RtlImageNtHeader(module);
    if (!module || !nt || nt != module + *(ULONG *)(module + 0x3c) || *(ULONG *)nt != 0x4550)
        ExitProcess(1);
    /* AMD64 optional header's export-directory RVA and size. */
    ULONG rva = *(ULONG *)(nt + 24 + 112), expected = *(ULONG *)(nt + 24 + 116), size;
    if (!rva || !expected || RtlImageDirectoryEntryToData(module, 1, 0, &size) != module + rva ||
        size != expected) ExitProcess(2);
    unsigned char *sec = RtlImageRvaToSection(nt, module, rva);
    if (!sec) ExitProcess(3);
    ULONG va = *(ULONG *)(sec + 12), offset = *(ULONG *)(sec + 20);
    unsigned char *raw = module + offset + (rva - va);
    void *last = 0;
    if (RtlImageRvaToVa(nt, module, rva, &last) != raw || last != sec ||
        RtlImageDirectoryEntryToData(module, 0, 0, &size) != raw || size != expected) ExitProcess(4);
    if (RtlImageRvaToVa(nt, module, 0xffffffff, 0)) ExitProcess(5);
    void *direct = RtlFindExportedRoutineByName(module, "ExitProcess");
    if (!direct || direct != GetProcAddress(module, "ExitProcess")) ExitProcess(6);
    if (RtlFindExportedRoutineByName(module, "HeapAlloc") ||
        RtlFindExportedRoutineByName(module, "no_such_export")) ExitProcess(7);
    ExitProcess(42);
}

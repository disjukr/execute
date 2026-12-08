#include <windows.h>
#include <ntstatus.h>

__declspec(dllimport) NTSTATUS WINAPI RtlGetLastNtStatus(void);
__declspec(dllimport) void WINAPI RtlSetLastWin32ErrorAndNtStatusFromNtStatus(NTSTATUS);

typedef HANDLE (WINAPI *process_heap_fn)(void);
typedef LPVOID (WINAPI *allocate_fn)(HANDLE, DWORD, SIZE_T);
typedef BOOL (WINAPI *free_fn)(HANDLE, DWORD, LPVOID);

static void seed_errors(void)
{
    RtlSetLastWin32ErrorAndNtStatusFromNtStatus(STATUS_OBJECT_NAME_NOT_FOUND);
    SetLastError(0xcafe6442);
}

static BOOL seeded_errors(void)
{
    return GetLastError() == 0xcafe6442 && RtlGetLastNtStatus() == STATUS_OBJECT_NAME_NOT_FOUND;
}

void start(void)
{
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    process_heap_fn k32_process_heap = (process_heap_fn)GetProcAddress(k32, "GetProcessHeap");
    allocate_fn k32_alloc = (allocate_fn)GetProcAddress(k32, "HeapAlloc");
    free_fn k32_free = (free_fn)GetProcAddress(k32, "HeapFree");
    if (!k32_process_heap || !k32_alloc || !k32_free) ExitProcess(1);

    seed_errors();
    HANDLE shared = GetProcessHeap();
    if (!shared || shared != k32_process_heap() || !seeded_errors()) ExitProcess(2);
    HANDLE separate = HeapCreate(0, 0, 0);
    if (!separate || separate == shared) ExitProcess(3);
    BYTE *raw = k32_alloc(separate, HEAP_ZERO_MEMORY, 37);
    BYTE *main_block = HeapAlloc(shared, HEAP_ZERO_MEMORY, 19);
    if (!raw || !main_block || raw[36] || main_block[18]) ExitProcess(4);
    raw[0] = 0x17;
    raw[36] = 0xb3;
    main_block[18] = 0x42;

    seed_errors();
    if (!HeapValidate(shared, 0, NULL) || !HeapValidate(separate, 0, NULL) ||
        !HeapValidate(separate, 0, raw) || !HeapValidate(shared, 0, main_block) ||
        HeapSize(separate, 0, raw) != 37 || HeapSize(shared, 0, main_block) != 19 ||
        !seeded_errors()) ExitProcess(5);
    if (HeapValidate(shared, 0, raw) || HeapValidate(NULL, 0, NULL) ||
        !seeded_errors()) ExitProcess(6);

    raw = HeapReAlloc(separate, HEAP_ZERO_MEMORY, raw, 129);
    if (!raw || !HeapValidate(separate, 0, raw) || HeapSize(separate, 0, raw) != 129 ||
        raw[0] != 0x17 || raw[36] != 0xb3 || main_block[18] != 0x42 || !seeded_errors())
        ExitProcess(7);
    for (SIZE_T i = 37; i < 129; i++) if (raw[i]) ExitProcess(8);

    if (HeapSize(NULL, 0, raw) != (SIZE_T)-1 || GetLastError() != ERROR_INVALID_PARAMETER ||
        RtlGetLastNtStatus() != STATUS_INVALID_PARAMETER) ExitProcess(9);
    seed_errors();
    if (!HeapFree(separate, 0, raw) || !k32_free(shared, 0, main_block) ||
        !HeapValidate(shared, 0, NULL) || !HeapValidate(separate, 0, NULL) ||
        !seeded_errors()) ExitProcess(10);

    ExitProcess(42);
}

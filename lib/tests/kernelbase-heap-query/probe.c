#include <windows.h>
#include <ntstatus.h>

__declspec(dllimport) NTSTATUS WINAPI RtlGetLastNtStatus(void);
__declspec(dllimport) void WINAPI RtlSetLastWin32ErrorAndNtStatusFromNtStatus(NTSTATUS);

static BOOL matches(DWORD err, NTSTATUS status)
{
    return GetLastError() == err && RtlGetLastNtStatus() == status;
}

void start(void)
{
    const SIZE_T sentinel = (SIZE_T)0x0123456789abcdefULL;
    struct { ULONG mode, guard; } value = {0xa056e974, 0x11335577};
    SIZE_T actual = sentinel;
    HANDLE common = GetProcessHeap(), private = HeapCreate(0, 0, 0);
    if (!common || !private || common == private) ExitProcess(1);
    BYTE *bytes = HeapAlloc(private, HEAP_ZERO_MEMORY, 61);
    if (!bytes || bytes[0] || !HeapValidate(private, 0, bytes)) ExitProcess(2);
    bytes[0] = 0xba;
    bytes[60] = 0xac;

    RtlSetLastWin32ErrorAndNtStatusFromNtStatus(STATUS_OBJECT_NAME_NOT_FOUND);
    SetLastError(0xcafe6442);
    if (!HeapQueryInformation(private, HeapCompatibilityInformation, &value, sizeof(value), &actual) ||
        actual != sizeof(ULONG) || value.mode || value.guard != 0x11335577 ||
        !matches(0xcafe6442, STATUS_OBJECT_NAME_NOT_FOUND) ||
        bytes[0] != 0xba || bytes[60] != 0xac) ExitProcess(3);

    value.mode = 0xa056e974;
    if (!HeapQueryInformation(common, HeapCompatibilityInformation, &value, sizeof(ULONG), NULL) ||
        value.mode || value.guard != 0x11335577 || !matches(0xcafe6442, STATUS_OBJECT_NAME_NOT_FOUND))
        ExitProcess(4);

    value.mode = 0xa056e974;
    actual = sentinel;
    if (HeapQueryInformation(private, HeapCompatibilityInformation, &value, 3, &actual) ||
        actual != sizeof(ULONG) || value.mode != 0xa056e974 || value.guard != 0x11335577 ||
        !matches(ERROR_INSUFFICIENT_BUFFER, STATUS_BUFFER_TOO_SMALL)) ExitProcess(5);
    actual = sentinel;
    if (HeapQueryInformation(private, HeapCompatibilityInformation, NULL, 0, &actual) ||
        actual != sizeof(ULONG) || !matches(ERROR_INSUFFICIENT_BUFFER, STATUS_BUFFER_TOO_SMALL))
        ExitProcess(6);

    actual = sentinel;
    if (HeapQueryInformation(private, (HEAP_INFORMATION_CLASS)77, &value, sizeof(value), &actual) ||
        actual != sentinel || value.mode != 0xa056e974 || value.guard != 0x11335577 ||
        !matches(ERROR_INVALID_PARAMETER, STATUS_INVALID_INFO_CLASS)) ExitProcess(7);
    if (HeapQueryInformation(NULL, HeapCompatibilityInformation, &value, sizeof(value), &actual) ||
        actual != sentinel || value.mode != 0xa056e974 || value.guard != 0x11335577 ||
        !matches(ERROR_NOACCESS, STATUS_ACCESS_VIOLATION)) ExitProcess(8);

    if (!HeapFree(private, 0, bytes) ||
        !HeapQueryInformation(private, HeapCompatibilityInformation, &value, sizeof(ULONG), NULL) ||
        value.mode || value.guard != 0x11335577) ExitProcess(9);
    ExitProcess(42);
}

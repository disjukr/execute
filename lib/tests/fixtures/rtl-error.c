typedef unsigned long ULONG;
__declspec(dllimport) ULONG __stdcall RtlNtStatusToDosError(ULONG);
__declspec(dllimport) ULONG __stdcall RtlNtStatusToDosErrorNoTeb(ULONG);
__declspec(dllimport) ULONG __stdcall RtlGetLastNtStatus(void);
__declspec(dllimport) ULONG __stdcall RtlGetLastWin32Error(void);
__declspec(dllimport) ULONG __stdcall GetLastError(void);
__declspec(dllimport) void __stdcall RtlSetLastWin32Error(ULONG);
__declspec(dllimport) void __stdcall RtlRestoreLastWin32Error(ULONG);
__declspec(dllimport) void __stdcall RtlSetLastWin32ErrorAndNtStatusFromNtStatus(ULONG);
__declspec(dllimport) void __stdcall ExitProcess(unsigned);

void start(void)
{
    const ULONG denied = 0xc0000022UL;
    const ULONG missing = 0xc0000034UL;
    RtlSetLastWin32ErrorAndNtStatusFromNtStatus(0);
    RtlSetLastWin32Error(234);
    if (RtlGetLastWin32Error() != 234 || GetLastError() != 234 || RtlGetLastNtStatus() != 0) ExitProcess(1);
    if (RtlNtStatusToDosErrorNoTeb(denied) != 5 || RtlGetLastNtStatus() != 0) ExitProcess(2);
    if (RtlNtStatusToDosError(denied) != 5 ||
        RtlGetLastNtStatus() != denied || RtlGetLastWin32Error() != 234) ExitProcess(3);
    RtlRestoreLastWin32Error(87);
    if (GetLastError() != 87 || RtlGetLastNtStatus() != denied) ExitProcess(4);
    RtlSetLastWin32ErrorAndNtStatusFromNtStatus(missing);
    if (RtlGetLastNtStatus() != missing || RtlGetLastWin32Error() != 2 || GetLastError() != 2) ExitProcess(5);
    ExitProcess(42);
}

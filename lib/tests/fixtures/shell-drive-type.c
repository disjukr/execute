#include <limits.h>
#include <windows.h>

__declspec(dllimport) int WINAPI OrdinalDriveType(int);

static void expect(int drive,int result,UINT code)
{
    SetLastError(0x1234);
    if (OrdinalDriveType(drive)!=result || GetLastError()!=0x1234)
        ExitProcess(code);
}

void start(void)
{
    HMODULE shell=GetModuleHandleW(L"shell32.dll");
    FARPROC named=GetProcAddress(shell,"DriveType");
    if (!named || GetProcAddress(shell,(LPCSTR)(UINT_PTR)64)!=named) ExitProcess(1);
    expect(-1,DRIVE_NO_ROOT_DIR,2);
    expect(26,DRIVE_NO_ROOT_DIR,3);
    expect(INT_MAX,DRIVE_NO_ROOT_DIR,4);
    expect(INT_MIN,DRIVE_NO_ROOT_DIR,5);
    LPCWSTR arg=GetCommandLineW();
    while (*arg) ++arg;
    if (arg[-1]==L'0') {
        expect(2,DRIVE_UNKNOWN,6);
        ExitProcess(42);
    }
    static const int values[]={DRIVE_REMOVABLE,DRIVE_NO_ROOT_DIR,DRIVE_FIXED,DRIVE_REMOTE,
        DRIVE_CDROM,DRIVE_RAMDISK,DRIVE_UNKNOWN,DRIVE_UNKNOWN,DRIVE_UNKNOWN,DRIVE_UNKNOWN};
    for (UINT i=0;i<ARRAYSIZE(values);++i) expect(i,values[i],10+i);
    ExitProcess(42);
}

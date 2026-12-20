#include <windows.h>
#include <shellapi.h>
#include "working-set.h"

#define IMAGE L"D:\\Programs\\Family\\wow64-process.exe"

static DWORD wait_child(HANDLE process)
{
    DWORD code;
    if (!process || WaitForSingleObject(process,15000)!=WAIT_OBJECT_0 ||
        !GetExitCodeProcess(process,&code) || !CloseHandle(process)) ExitProcess(1);
    return code;
}

void start(void)
{
    LPCWSTR cmd=GetCommandLineW();
    if (!lstrcmpW(cmd,L"child")) ExitProcess(111);
    if (!lstrcmpW(cmd,L"\"" IMAGE L"\" one \"two three\"")) ExitProcess(112);
    if (lstrcmpW(cmd,L"parent")) ExitProcess(2);
    check_working_set();

    WCHAR child[]=L"child";
    STARTUPINFOW si={.cb=sizeof(si)};
    struct { PROCESS_INFORMATION pi; DWORD guard; } data={.guard=42};
    if (!CreateProcessW(IMAGE,child,NULL,NULL,FALSE,0,NULL,NULL,&si,&data.pi)) ExitProcess(3);
    if (data.guard!=42 || !data.pi.dwProcessId || !data.pi.dwThreadId ||
        GetProcessId(data.pi.hProcess)!=data.pi.dwProcessId ||
        GetThreadId(data.pi.hThread)!=data.pi.dwThreadId) ExitProcess(4);
    if (!CloseHandle(data.pi.hThread) || wait_child(data.pi.hProcess)!=111) ExitProcess(5);

    SHELLEXECUTEINFOW info={.cbSize=sizeof(info),.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_FLAG_NO_UI,
        .lpVerb=L"open",.lpFile=IMAGE,.lpParameters=L"one \"two three\"",.nShow=SW_SHOWNORMAL};
    if (!ShellExecuteExW(&info) || (UINT_PTR)info.hInstApp<=32 || wait_child(info.hProcess)!=112) ExitProcess(6);
    if ((UINT_PTR)ShellExecuteW(NULL,L"invalid",IMAGE,NULL,NULL,SW_SHOWNORMAL)!=SE_ERR_NOASSOC ||
        GetLastError()!=ERROR_NOT_SUPPORTED) ExitProcess(7);
    if (CreateProcessW(IMAGE,NULL,NULL,NULL,FALSE,EXTENDED_STARTUPINFO_PRESENT,NULL,NULL,&si,&data.pi) ||
        GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(8);
    SHELLEXECUTEINFOA ansi={.cbSize=sizeof(ansi),.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_FLAG_NO_UI,
        .lpVerb="open",.lpFile="D:\\Programs\\Family\\wow64-process.exe",
        .lpParameters="one \"two three\"",.nShow=SW_SHOWNORMAL};
    if (!ShellExecuteExA(&ansi) || (UINT_PTR)ansi.hInstApp<=32 || wait_child(ansi.hProcess)!=112) ExitProcess(9);
    if ((UINT_PTR)ShellExecuteA(NULL,"invalid",ansi.lpFile,NULL,NULL,SW_SHOWNORMAL)!=SE_ERR_NOASSOC ||
        GetLastError()!=ERROR_NOT_SUPPORTED) ExitProcess(10);
    ExitProcess(42);
}

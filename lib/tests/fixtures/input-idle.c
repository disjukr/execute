#include <windows.h>

#define CHECK(test,code) do { if (!(test)) ExitProcess(code); } while (0)

#ifdef _WIN64
#define IMAGE L"D:\\Programs\\Family\\input-idle.exe"
#else
#define IMAGE L"D:\\Programs\\Family\\wow64-input-idle.exe"
#endif

void start(void)
{
    const WCHAR mode=GetCommandLineW()[0];
    MSG msg;
    HANDLE finish=CreateEventW(NULL,TRUE,FALSE,L"ExecuteIdleFixture");
    CHECK(finish,1);
    if (mode==L'!') {
        PeekMessageW(&msg,NULL,0,0,PM_NOREMOVE);
        CHECK(WaitForInputIdle(GetCurrentProcess(),0)==WAIT_TIMEOUT,2);
        CHECK(MsgWaitForMultipleObjectsEx(1,&finish,15000,QS_ALLINPUT,0)==WAIT_OBJECT_0,3);
        CHECK(WaitForInputIdle(GetCurrentProcess(),0)==0,4);
        ExitProcess(42);
    }
    if (mode==L'@') {
        CHECK(SetTimer(NULL,0,100,NULL),5);
        CHECK(GetMessageW(&msg,NULL,0,0)>0 && msg.message==WM_TIMER,6);
        CHECK(WaitForInputIdle(GetCurrentProcess(),0)==0,7);
        ExitProcess(42);
    }
    CHECK(WaitForInputIdle(NULL,0)==WAIT_FAILED && GetLastError()==ERROR_INVALID_HANDLE,8);
    CHECK(WaitForInputIdle(finish,0)==WAIT_FAILED && GetLastError()==ERROR_INVALID_HANDLE,9);
    CHECK(WaitForInputIdle(GetCurrentThread(),0)==WAIT_FAILED && GetLastError()==ERROR_INVALID_PARAMETER,10);
    for (int timer=0;timer<2;timer++) {
        STARTUPINFOW si={.cb=sizeof(si)};
        PROCESS_INFORMATION pi;
        WCHAR command[]={timer ? L'@' : L'!',0};
        CHECK(CreateProcessW(IMAGE,command,NULL,NULL,FALSE,CREATE_SUSPENDED,NULL,NULL,&si,&pi),11);
        SetLastError(731);
        CHECK(WaitForInputIdle(pi.hProcess,0)==WAIT_TIMEOUT && GetLastError()==731,12);
        CHECK(ResumeThread(pi.hThread)==1,13);
        CHECK(WaitForInputIdle(pi.hProcess,15000)==0,14);
        if (!timer) {
            CHECK(WaitForInputIdle(pi.hProcess,0)==0 && SetEvent(finish),15);
        }
        DWORD code;
        CHECK(WaitForSingleObject(pi.hProcess,15000)==WAIT_OBJECT_0,16);
        CHECK(GetExitCodeProcess(pi.hProcess,&code) && code==42,17);
        SetLastError(732);
        CHECK(WaitForInputIdle(pi.hProcess,0)==WAIT_FAILED && GetLastError()==732,18);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    CHECK(WaitForInputIdle(GetCurrentProcess(),0)==WAIT_TIMEOUT,19);
    CloseHandle(finish);
    ExitProcess(42);
}

/* Exercise filesystem ownership when Wine recycles a process ID. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static DWORD WINAPI empty_thread(void *unused) { return 0; }

static void child(void)
{
    static const WCHAR directory[]=L"C:\\Apps";
    static const WCHAR path[]=L"C:\\Apps\\file-lifetime.dat";
    DWORD value=GetCurrentProcessId(), size=0, copy=0;
    const WCHAR *command=GetCommandLineW()+1;
    ULONG_PTR inherited=0;
    for (unsigned i=0;i<8;i++) inherited=(inherited<<4)|(command[i]-'A');
    HANDLE reader=(HANDLE)inherited,dup;
    DWORD flags=0;
    if (!GetHandleInformation(reader,&flags) || !(flags&HANDLE_FLAG_INHERIT) ||
        !DuplicateHandle(GetCurrentProcess(),reader,GetCurrentProcess(),&dup,0,FALSE,DUPLICATE_SAME_ACCESS) ||
        !CloseHandle(reader) || !ReadFile(dup,&copy,4,&size,NULL) || size!=4 || copy!=0x12345678 ||
        !CloseHandle(dup)) ExitProcess(15);
    HANDLE watch=FindFirstChangeNotificationW(directory,FALSE,FILE_NOTIFY_CHANGE_FILE_NAME);
    if (watch==INVALID_HANDLE_VALUE) ExitProcess(11);
    HANDLE file=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,0,NULL,CREATE_NEW,0,NULL);
    if (file==INVALID_HANDLE_VALUE) ExitProcess(12);
    if (!WriteFile(file,&value,sizeof(value),&size,NULL) || size!=sizeof(value) ||
        SetFilePointer(file,0,NULL,FILE_BEGIN)!=0 ||
        !ReadFile(file,&copy,sizeof(copy),&size,NULL) || size!=sizeof(copy) || copy!=value)
        ExitProcess(13);
    if (WaitForSingleObject(watch,3000)!=WAIT_OBJECT_0 ||
        !FindCloseChangeNotification(watch) || !CloseHandle(file) || !DeleteFileW(path))
        ExitProcess(14);
    ExitProcess(42);
}

static PROCESS_INFORMATION launch(void)
{
    STARTUPINFOW si={.cb=sizeof(si)};
    PROCESS_INFORMATION pi;
    WCHAR command[10]=L"!";
    SECURITY_ATTRIBUTES attrs={sizeof(attrs),NULL,TRUE};
    static const WCHAR path[]=L"C:\\Apps\\inherited.dat";
    HANDLE file=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,0,&attrs,CREATE_NEW,0,NULL);
    DWORD code,bytes,value=0x12345678;
    if (file==INVALID_HANDLE_VALUE || !WriteFile(file,&value,4,&bytes,NULL) || bytes!=4 ||
        SetFilePointer(file,0,NULL,FILE_BEGIN)!=0) ExitProcess(27);
    for (unsigned i=0;i<8;i++) command[i+1]='A'+(((ULONG_PTR)file>>(28-i*4))&15);
    if (!CreateProcessW(L"C:\\Apps\\file-lifetime.exe",command,NULL,NULL,TRUE,0,NULL,NULL,&si,&pi))
        ExitProcess(21);
    if (WaitForSingleObject(pi.hProcess,15000)!=WAIT_OBJECT_0 ||
        !GetExitCodeProcess(pi.hProcess,&code)) ExitProcess(22);
    if (code!=42) ExitProcess(100+code);
    if (SetFilePointer(file,0,NULL,FILE_CURRENT)!=4 || !CloseHandle(file) || !DeleteFileW(path)) ExitProcess(28);
    if (!CloseHandle(pi.hThread) || !CloseHandle(pi.hProcess)) ExitProcess(23);
    return pi;
}

void start(void)
{
    if (GetCommandLineW()[0]=='!') child();
    PROCESS_INFORMATION first=launch();
    /* Wine's first 512 IDs are allocated sequentially. It then draws
       from one FIFO for both processes and threads. The first child's
       thread ID is freed immediately before its process ID. */
    for (unsigned i=0;i<600;i++) {
        DWORD id;
        HANDLE thread=CreateThread(NULL,0,empty_thread,NULL,0,&id);
        if (!thread || WaitForSingleObject(thread,5000)!=WAIT_OBJECT_0 ||
            !CloseHandle(thread)) ExitProcess(24);
        if (id==first.dwThreadId) {
            PROCESS_INFORMATION second=launch();
            ExitProcess(first.dwProcessId==second.dwProcessId ? 42 : 25);
        }
    }
    ExitProcess(26);
}

#include <windows.h>

static void check_port(void)
{
    HANDLE port=CreateIoCompletionPort(INVALID_HANDLE_VALUE,NULL,0,0);
    struct { ULONG_PTR key; DWORD guard; } key={0,42};
    struct { OVERLAPPED *ptr; DWORD guard; } op={NULL,37};
    struct { OVERLAPPED_ENTRY item[2]; DWORD guard; } queue={.guard=19};
    OVERLAPPED first={0};
    DWORD count;
    if (!port || !PostQueuedCompletionStatus(port,17,0xfedcba98,&first) ||
        !GetQueuedCompletionStatus(port,&count,&key.key,&op.ptr,0) || count!=17 ||
        key.key!=0xfedcba98 || key.guard!=42 || op.ptr!=&first || op.guard!=37 ||
        GetQueuedCompletionStatus(port,&count,&key.key,&op.ptr,0) || GetLastError()!=WAIT_TIMEOUT ||
        op.ptr || op.guard!=37) ExitProcess(190);
    if (!PostQueuedCompletionStatus(port,21,11,NULL) ||
        !PostQueuedCompletionStatus(port,42,0x80000001,&first) ||
        !GetQueuedCompletionStatusEx(port,queue.item,2,&count,0,FALSE) || count!=2 ||
        queue.item[0].lpCompletionKey!=11 || queue.item[0].lpOverlapped ||
        queue.item[0].Internal || queue.item[0].dwNumberOfBytesTransferred!=21 ||
        queue.item[1].lpCompletionKey!=0x80000001 || queue.item[1].lpOverlapped!=&first ||
        queue.item[1].Internal || queue.item[1].dwNumberOfBytesTransferred!=42 ||
        queue.guard!=19) ExitProcess(191);
    static OVERLAPPED_ENTRY many[129];
    for (DWORD i=0;i<128;i++)
        if (!PostQueuedCompletionStatus(port,i,0x80000000+i,&first)) ExitProcess(192);
    if (!GetQueuedCompletionStatusEx(port,many,129,&count,1000,FALSE) || count!=128) ExitProcess(193);
    for (DWORD i=0;i<count;i++)
        if (many[i].lpCompletionKey!=0x80000000+i || many[i].lpOverlapped!=&first ||
            many[i].dwNumberOfBytesTransferred!=i) ExitProcess(194);
    if (!CloseHandle(port)) ExitProcess(195);
}

void start(void)
{
    check_port();
    HANDLE signal=CreateEventW(NULL,FALSE,FALSE,NULL), waiter=CreateEventW(NULL,FALSE,TRUE,NULL);
    if (!signal || !waiter || SignalObjectAndWait(signal,waiter,0,FALSE)!=WAIT_OBJECT_0 ||
        WaitForSingleObject(signal,0)!=WAIT_OBJECT_0 || !CloseHandle(signal) || !CloseHandle(waiter))
        ExitProcess(91);
    SECURITY_ATTRIBUTES attr={sizeof(attr),NULL,TRUE};
    HANDLE mutex=CreateMutexA(&attr,TRUE,"Wow64Mutex");
    if (!mutex) ExitProcess(1);
    HANDLE other=CreateMutexW(NULL,FALSE,L"Wow64Mutex");
    if (!other || GetLastError()!=ERROR_ALREADY_EXISTS) ExitProcess(2);
    if (!ReleaseMutex(other) || !CloseHandle(other) || !CloseHandle(mutex)) ExitProcess(3);
    HANDLE event=CreateEventW(NULL,FALSE,FALSE,NULL);
    if (!event || WaitForSingleObject(event,0)!=WAIT_TIMEOUT || !SetEvent(event) ||
        WaitForSingleObjectEx(event,0,FALSE)!=WAIT_OBJECT_0 ||
        WaitForSingleObject(event,0)!=WAIT_TIMEOUT || !CloseHandle(event)) ExitProcess(4);
    event=CreateEventA(NULL,TRUE,TRUE,NULL);
    if (!event || WaitForSingleObject(event,0)!=WAIT_OBJECT_0 ||
        WaitForSingleObject(event,0)!=WAIT_OBJECT_0 || !ResetEvent(event) ||
        WaitForSingleObject(event,0)!=WAIT_TIMEOUT || !CloseHandle(event)) ExitProcess(5);
    HANDLE sem=CreateSemaphoreW(NULL,1,2,NULL);
    LONG count=-1;
    if (!sem || WaitForSingleObject(sem,0)!=WAIT_OBJECT_0 ||
        !ReleaseSemaphore(sem,2,&count) || count!=0 || !CloseHandle(sem)) ExitProcess(6);
    HANDLE handles[]={CreateEventW(NULL,TRUE,FALSE,NULL),CreateEventW(NULL,TRUE,TRUE,NULL)};
    if (!handles[0] || !handles[1] ||
        WaitForMultipleObjects(2,handles,FALSE,0)!=WAIT_OBJECT_0+1 ||
        WaitForMultipleObjectsEx(2,handles,TRUE,0,FALSE)!=WAIT_TIMEOUT ||
        !SetEvent(handles[0]) || WaitForMultipleObjectsEx(2,handles,TRUE,0,TRUE)!=WAIT_OBJECT_0) ExitProcess(20);
    CloseHandle(handles[0]);
    CloseHandle(handles[1]);
    HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,GetCurrentProcessId());
    if (!process || GetProcessId(process)!=GetCurrentProcessId() || !CloseHandle(process)) ExitProcess(21);
    HANDLE current=GetCurrentProcess();
    struct { HANDLE value; DWORD sentinel; } copy={NULL,43};
    event=CreateEventW(NULL,TRUE,FALSE,NULL);
    if (!event || !DuplicateHandle(current,event,current,&copy.value,0,FALSE,DUPLICATE_SAME_ACCESS) ||
        copy.sentinel!=43 || !SetEvent(event) || !CloseHandle(event) ||
        WaitForSingleObject(copy.value,0)!=WAIT_OBJECT_0 || !CloseHandle(copy.value)) ExitProcess(22);
    HANDLE section=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,4096,L"test-wow64-section");
    HANDLE again=OpenFileMappingW(FILE_MAP_READ,FALSE,L"test-wow64-section");
    if (!section || !again) ExitProcess(15);
    BYTE *read=MapViewOfFileEx(again,FILE_MAP_READ,0,0,4096,NULL);
    BYTE *write=MapViewOfFile(section,FILE_MAP_WRITE,0,0,0);
    if (!read || !write || read==write) ExitProcess(16);
    write[0]=42;
    if (read[0]!=42 || !FlushViewOfFile(write,1) || !UnmapViewOfFile(read) ||
        !UnmapViewOfFile(write) || !CloseHandle(again) || !CloseHandle(section)) ExitProcess(17);
    ExitProcess(42);
}

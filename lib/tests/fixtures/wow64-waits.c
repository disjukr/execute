#include <windows.h>

void start(void)
{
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
    ExitProcess(42);
}

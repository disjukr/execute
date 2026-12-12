#include <windows.h>
#include <bcrypt.h>

/* The native framework queries topology before starting the managed app. */
static volatile int hits;
static LONG WINAPI handler(EXCEPTION_POINTERS *p) {
    if(p->ExceptionRecord->ExceptionCode!=0xe0000001) return EXCEPTION_CONTINUE_SEARCH;
    ++hits;
    return EXCEPTION_CONTINUE_EXECUTION;
}

void start(void) {
    DWORD bytes=0;
    if(GetLogicalProcessorInformation(NULL,&bytes)||!bytes||GetLastError()!=ERROR_INSUFFICIENT_BUFFER) ExitProcess(1);
    HANDLE h=CreateMemoryResourceNotification(LowMemoryResourceNotification);
    if (!h || !CloseHandle(h)) ExitProcess(2);
    PVOID v=AddVectoredExceptionHandler(1,handler);
    if (!v) ExitProcess(3);
    RaiseException(0xe0000001,0,0,NULL);
    if (hits!=1||!RemoveVectoredExceptionHandler(v)||RemoveVectoredExceptionHandler(v)) ExitProcess(4);
    UCHAR data[32];
    if (BCryptGenRandom(NULL,data,sizeof(data),BCRYPT_USE_SYSTEM_PREFERRED_RNG)) ExitProcess(5);
    ULONG len=0,size=0;
    if (BCryptGetProperty(BCRYPT_SHA256_ALG_HANDLE,BCRYPT_HASH_LENGTH,(PUCHAR)&len,4,&size,0)||size!=4||len!=32) ExitProcess(6);
    ExitProcess(0);
}

#include <windows.h>

#ifdef BUILD_WORKER_LOADER_DLL
BOOL WINAPI DllMain(HINSTANCE image,DWORD reason,void *reserved)
{
    if (reason!=DLL_PROCESS_ATTACH) return TRUE;
    WCHAR path[MAX_PATH];
    DWORD size=GetModuleFileNameW(image,path,ARRAYSIZE(path));
    if (size<6 || size==ARRAYSIZE(path)) return FALSE;
    const unsigned index=(path[size-6]-L'0')*10+path[size-5]-L'0';
    if (index==39) {
        /* A valid entry point can run past 50 million guest instructions. */
        unsigned count=25000001;
        __asm__ volatile ("1: decl %0; jnz 1b" : "+r"(count) : : "cc");
        return count==0;
    }
    path[size-6]=L'0'+(index+1)/10;
    path[size-5]=L'0'+(index+1)%10;
    return LoadLibraryW(path)!=NULL;
}
#else
static DWORD WINAPI load_chain(void *arg)
{
    return LoadLibraryW(L"C:\\apps\\leaf00.dll") ? 42 : 1;
}

void start(void)
{
    HANDLE thread=CreateThread(NULL,0,load_chain,NULL,0,NULL);
    DWORD code;
    if (!thread || WaitForSingleObject(thread,30000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(thread,&code) || !CloseHandle(thread)) ExitProcess(2);
    ExitProcess(code);
}
#endif

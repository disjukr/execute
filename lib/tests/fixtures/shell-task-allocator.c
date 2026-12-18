#define COBJMACROS
#include <windows.h>
#include <objbase.h>

void start(void)
{
    HMODULE shell=LoadLibraryW(L"shell32.dll");
    if (!shell) ExitProcess(1);
    HRESULT (WINAPI *get)(IMalloc **)=(void *)GetProcAddress(shell,"SHGetMalloc");
    void *(WINAPI *alloc)(SIZE_T)=(void *)GetProcAddress(shell,"SHAlloc");
    void (WINAPI *release)(void *)=(void *)GetProcAddress(shell,"SHFree");
    if (!get || !alloc || !release ||
        GetProcAddress(shell,MAKEINTRESOURCEA(196))!=(FARPROC)alloc ||
        GetProcAddress(shell,MAKEINTRESOURCEA(195))!=(FARPROC)release) ExitProcess(2);
    IMalloc *task=NULL,*other=NULL;
    if (get(&task)!=S_OK || !task) ExitProcess(3);
    HMODULE ole=LoadLibraryW(L"ole32.dll");
    HRESULT (WINAPI *com)(DWORD,IMalloc **)=(void *)GetProcAddress(ole,"CoGetMalloc");
    if (!com || com(MEMCTX_TASK,&other)!=S_OK || task!=other) ExitProcess(4);
    BYTE *p=alloc(42);
    if (!p || IMalloc_DidAlloc(task,p)!=1 || IMalloc_GetSize(task,p)<42) ExitProcess(5);
    p[41]=88;
    p=IMalloc_Realloc(task,p,96);
    if (!p || p[41]!=88 || IMalloc_GetSize(other,p)<96) ExitProcess(6);
    release(p);
    p=IMalloc_Alloc(other,55);
    if (!p || IMalloc_GetSize(task,p)<55) ExitProcess(7);
    release(p);
    p=alloc(24);
    if (!p) ExitProcess(8);
    IMalloc_Free(other,p);
    IMalloc_Release(other);
    IMalloc_Release(task);
    ExitProcess(42);
}

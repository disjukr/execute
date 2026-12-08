/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

__declspec(dllimport) void *NTAPI RtlPcToFileHeader(void *pc,void **image);
__declspec(dllimport) int _cputs(const char *);
typedef BOOL (WINAPI *observe_fn)(DWORD,const DWORD **);

static const WCHAR full_path[]=L"C:\\Fixture\\lookup-authored.dll";
static const WCHAR folded_path[]=L"c:\\fIXTURE\\LOOKUP-AUTHORED.DlL";
static const WCHAR wrong_path[]=L"C:\\Fixture\\Missing\\lookup-authored.dll";
static const WCHAR leaf[]=L"lookup-authored.dll";
static const WCHAR folded_leaf[]=L"LoOkUp-AUTHORED";
static volatile LONG checked_before_load, loaded;
static DWORD root_tid;
static HMODULE expected_main, expected_dll;
static observe_fn observe_image;

static BOOL same_name(const WCHAR *name,HMODULE expected)
{
    SetLastError(0x4be28);
    const HMODULE actual=GetModuleHandleW(name);
    const DWORD error=GetLastError();
    return actual==expected && error==(expected ? 0x4be28 : ERROR_MOD_NOT_FOUND);
}

static BOOL same_address(void *address,HMODULE expected)
{
    void *actual=(void *)1;
    SetLastError(0x9be28);
    void *ret=RtlPcToFileHeader(address,&actual);
    return ret==expected && actual==expected && GetLastError()==0x9be28;
}

static BOOL await(volatile LONG *flag)
{
    for (unsigned i=0;i<6000;i++) {
        if (InterlockedCompareExchange(flag,0,0)==1) return TRUE;
        if (WaitForSingleObject(GetCurrentThread(),1)!=WAIT_TIMEOUT) return FALSE;
    }
    return FALSE;
}

static BOOL before_load(void)
{
    return same_name(NULL,expected_main) && same_name(leaf,NULL) &&
        same_name(folded_leaf,NULL) && same_name(folded_path,NULL);
}

static BOOL after_load(void *own_pc)
{
    const DWORD *data=NULL;
    return expected_dll && expected_dll!=expected_main && observe_image &&
        same_name(NULL,expected_main) && same_name(leaf,expected_dll) &&
        same_name(folded_leaf,expected_dll) && same_name(full_path,expected_dll) &&
        same_name(folded_path,expected_dll) && same_name(wrong_path,NULL) &&
        observe_image(root_tid,&data) && data && *data==0x983ab218 &&
        same_address((void *)observe_image,expected_dll) &&
        same_address((char *)(void *)observe_image+1,expected_dll) &&
        same_address((void *)data,expected_dll) &&
        same_address(expected_dll,expected_dll) &&
        same_address(own_pc,expected_main) &&
        same_address(&data,NULL);
}

static DWORD WINAPI Worker(void *unused)
{
    if (GetCurrentThreadId()==root_tid || !before_load()) return 21;
    InterlockedExchange(&checked_before_load,1);
    if (!await(&loaded) || !after_load((void *)Worker)) return 22;
    return 27;
}

void Start(void)
{
    root_tid=GetCurrentThreadId();
    expected_main=GetModuleHandleW(NULL);
    if (!expected_main || !before_load() || !same_address((void *)Start,expected_main))
        ExitProcess(10);
    _cputs("main:unopened-module-misses\n");
    HANDLE worker=CreateThread(NULL,0,Worker,NULL,0,NULL);
    if (!worker || !await(&checked_before_load)) ExitProcess(11);
    /* Emit after observing the actual worker result. Independent browser
       message queues need not preserve order across different Workers. */
    _cputs("worker:unopened-module-misses\n");

    /* This is the only operation in the fixture that requests a load. */
    expected_dll=LoadLibraryW(full_path);
    if (!expected_dll) ExitProcess(12);
    observe_image=(observe_fn)GetProcAddress(expected_dll,"Observe");
    if (!after_load((void *)Start)) ExitProcess(13);
    _cputs("main:same-image-name-and-address\n");
    InterlockedExchange(&loaded,1);
    DWORD code;
    if (WaitForSingleObject(worker,6000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(worker,&code) || code!=27 || !CloseHandle(worker))
        ExitProcess(14);
    _cputs("worker:same-image-name-and-address\n");
    ExitProcess(42);
}

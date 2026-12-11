#include <windows.h>
#include <appmodel.h>

static HANDLE work_done;
static DWORD callback_thread;
static void *callback_context;

static DWORD WINAPI work_callback(void *context)
{
    callback_thread=GetCurrentThreadId();
    callback_context=context;
    SetEvent(work_done);
    return 0;
}

static DWORD check_exports(void)
{
    LANGID language=GetSystemDefaultLangID();
    LCID locale=GetThreadLocale();
    if (!language || language!=LANGIDFROMLCID(GetSystemDefaultLCID())) return 1;
    if (!locale || locale!=GetUserDefaultLCID()) return 2;
    if (CompareStringW(locale,NORM_IGNORECASE,L"Guest",-1,L"guest",-1)!=CSTR_EQUAL) return 3;

    ATOM atom=AddAtomW(L"Execute.RichEdit.Atom");
    if (!atom || FindAtomA("execute.richedit.atom")!=atom || FindAtomA("#37")!=37) return 4;
    if (DeleteAtom(atom) || FindAtomA("execute.richedit.atom")) return 5;

    HGLOBAL fixed=GlobalAlloc(GMEM_FIXED,16);
    if (!fixed || GlobalFlags(fixed)!=0 || GlobalFree(fixed)) return 6;
    HGLOBAL movable=GlobalAlloc(GMEM_MOVEABLE|GMEM_DISCARDABLE,16);
    if (!movable || !(GlobalFlags(movable)&GMEM_DISCARDABLE)) return 7;
    if (!GlobalLock(movable) || (GlobalFlags(movable)&0xff)!=1) return 8;
    SetLastError(ERROR_INVALID_FUNCTION);
    if (GlobalUnlock(movable) || GetLastError()!=ERROR_SUCCESS || (GlobalFlags(movable)&0xff)) return 9;
    if (GlobalReAlloc(movable,0,GMEM_MOVEABLE)!=movable ||
        !(GlobalFlags(movable)&GMEM_DISCARDED) || GlobalFree(movable)) return 10;
    if (GlobalFlags(NULL)!=GMEM_INVALID_HANDLE || GetLastError()!=ERROR_INVALID_HANDLE) return 11;

    UINT32 chars=0;
    if (GetPackageFullName(GetCurrentProcess(),&chars,NULL)!=APPMODEL_ERROR_NO_PACKAGE) return 12;

    work_done=CreateEventW(NULL,FALSE,FALSE,NULL);
    if (!work_done || !QueueUserWorkItem(work_callback,&chars,WT_EXECUTELONGFUNCTION)) return 13;
    if (WaitForSingleObject(work_done,5000)!=WAIT_OBJECT_0 ||
        callback_context!=&chars || !callback_thread || callback_thread==GetCurrentThreadId()) return 14;
    if (!CloseHandle(work_done)) return 15;
    return 42;
}

void start(void)
{
    ExitProcess(check_exports());
}

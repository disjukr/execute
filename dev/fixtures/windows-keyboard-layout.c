#include <windows.h>

static HKL initial,alternate,reported;
static unsigned notifications;

static BOOL has_name(HKL layout)
{
    WCHAR name[KL_NAMELENGTH+1];
    name[KL_NAMELENGTH]=L'!';
    if (!GetKeyboardLayoutNameW(name) || name[KL_NAMELENGTH-1] || name[KL_NAMELENGTH]!=L'!')
        return FALSE;
    const DWORD value=(DWORD)(UINT_PTR)layout;
    DWORD id=HIWORD(value)&0xf000 ? value : HIWORD(value);
    static const WCHAR hex[]=L"0123456789ABCDEF";
    for (unsigned i=KL_NAMELENGTH-1;i;--i,id>>=4)
        if (name[i-1]!=hex[id&15]) return FALSE;
    return TRUE;
}

static LRESULT CALLBACK window_proc(HWND window,UINT message,WPARAM wparam,LPARAM lparam)
{
    if (message==WM_INPUTLANGCHANGE) {
        reported=(HKL)lparam;
        if (reported!=GetKeyboardLayout(0)) ExitProcess(2);
        ++notifications;
    }
    return DefWindowProcW(window,message,wparam,lparam);
}

static DWORD WINAPI other_thread(void *unused)
{
    if (GetKeyboardLayout(0)!=initial || !has_name(initial)) return 3;
    HKL variant=(HKL)(UINT_PTR)(DWORD)MAKELONG(LOWORD(initial),0xe014);
    if (ActivateKeyboardLayout(variant,0)!=initial ||
        GetKeyboardLayout(GetCurrentThreadId())!=variant || !has_name(variant))
        return 4;
    return 42;
}

void start(void)
{
    DWORD language=0;
    if (!GetLocaleInfoW(LOCALE_USER_DEFAULT,LOCALE_ILANGUAGE|LOCALE_RETURN_NUMBER,
                        (WCHAR *)&language,sizeof(language)/sizeof(WCHAR)))
        ExitProcess(5);
    initial=(HKL)(UINT_PTR)(DWORD)MAKELONG(language,language);
    if (GetKeyboardLayout(0)!=initial || !has_name(initial)) ExitProcess(6);
    if (GetKeyboardLayoutNameW(NULL) || GetLastError()!=ERROR_NOACCESS) ExitProcess(7);

    const HINSTANCE instance=GetModuleHandleW(NULL);
    const WNDCLASSW cls={.lpfnWndProc=window_proc,.hInstance=instance,.lpszClassName=L"Execute layout probe"};
    if (!RegisterClassW(&cls)) ExitProcess(8);
    HWND window=CreateWindowExW(0,cls.lpszClassName,L"",WS_VISIBLE|WS_POPUP,10,10,100,80,
                                NULL,NULL,instance,NULL);
    if (!window) ExitProcess(9);
    SetFocus(window);
    if (GetFocus()!=window) ExitProcess(10);

    alternate=(HKL)(UINT_PTR)(DWORD)MAKELONG(language,language==0x0c0a ? 0x0412 : 0x0c0a);
    HKL listed=NULL;
    SetLastError(0x4321);
    if (ActivateKeyboardLayout(alternate,0)!=initial || GetLastError()!=0x4321 ||
        GetKeyboardLayout(0)!=alternate || !has_name(alternate) ||
        GetKeyboardLayoutList(1,&listed)!=1 || listed!=alternate ||
        notifications!=1 || reported!=alternate)
        ExitProcess(11);
    if (ActivateKeyboardLayout(alternate,KLF_REORDER)!=alternate || notifications!=1)
        ExitProcess(12);
    HKL foreign=(HKL)(UINT_PTR)(DWORD)MAKELONG(language==0x0409 ? 0x0412 : 0x0409,0x0409);
    if (ActivateKeyboardLayout(foreign,0) || GetLastError()!=ERROR_CALL_NOT_IMPLEMENTED ||
        ActivateKeyboardLayout((HKL)HKL_NEXT,0) || GetLastError()!=ERROR_CALL_NOT_IMPLEMENTED ||
        ActivateKeyboardLayout(initial,KLF_SETFORPROCESS) || GetLastError()!=ERROR_CALL_NOT_IMPLEMENTED ||
        GetKeyboardLayout(0)!=alternate || notifications!=1)
        ExitProcess(13);

    DWORD result;
    HANDLE other=CreateThread(NULL,0,other_thread,NULL,0,NULL);
    if (!other || WaitForSingleObject(other,5000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(other,&result) || !CloseHandle(other)) ExitProcess(14);
    if (result!=42) ExitProcess(result);
    if (GetKeyboardLayout(0)!=alternate || notifications!=1 ||
        ActivateKeyboardLayout(initial,0)!=alternate ||
        GetKeyboardLayout(0)!=initial || !has_name(initial) ||
        notifications!=2 || reported!=initial || !DestroyWindow(window))
        ExitProcess(15);
    ExitProcess(42);
}

#include <windows.h>

void start(void)
{
    HWINSTA station=GetProcessWindowStation();
    HDESK desktop=GetThreadDesktop(GetCurrentThreadId());
    USEROBJECTFLAGS flags;
    DWORD size;
    if (!station || !desktop || (HANDLE)station==(HANDLE)desktop || InSendMessage() ||
        !GetUserObjectInformationW(station,UOI_FLAGS,&flags,sizeof(flags),&size) ||
        size!=sizeof(flags) || !(flags.dwFlags&WSF_VISIBLE)) ExitProcess(6);
    UINT atom=RegisterWindowMessageW(L"Wow64 test");
    if (atom<0xc000 || atom!=RegisterWindowMessageA("Wow64 test") ||
        atom!=RegisterClipboardFormatW(L"Wow64 test")) ExitProcess(1);
    if (ChangeWindowMessageFilter(WM_DROPFILES,MSGFLT_ADD) || GetLastError()!=ERROR_NOT_SUPPORTED ||
        ChangeWindowMessageFilter(0x10000,MSGFLT_ADD) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(7);
    if (!GetSysColor(COLOR_WINDOW) || !GetSysColorBrush(COLOR_WINDOW)) ExitProcess(2);
    UINT_PTR id=SetTimer(NULL,0,1000,NULL);
    if (!id || !KillTimer(NULL,id) || KillTimer(NULL,id)) ExitProcess(3);
    if (MessageBoxA(NULL,"Continue?","WoW64 question",MB_YESNO|MB_DEFBUTTON2)!=IDNO)
        ExitProcess(4);
    if (MessageBoxW(NULL,L"Unicode \x2603",L"WoW64",MB_OK|MB_TASKMODAL)!=IDOK)
        ExitProcess(5);
    ExitProcess(42);
}

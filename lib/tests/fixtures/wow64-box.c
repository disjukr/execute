#include <windows.h>

void start(void)
{
    UINT atom=RegisterWindowMessageW(L"Wow64 test");
    if (atom<0xc000 || atom!=RegisterWindowMessageA("Wow64 test") ||
        atom!=RegisterClipboardFormatW(L"Wow64 test")) ExitProcess(1);
    if (!GetSysColor(COLOR_WINDOW) || !GetSysColorBrush(COLOR_WINDOW)) ExitProcess(2);
    UINT_PTR id=SetTimer(NULL,0,1000,NULL);
    if (!id || !KillTimer(NULL,id) || KillTimer(NULL,id)) ExitProcess(3);
    if (MessageBoxA(NULL,"Continue?","WoW64 question",MB_YESNO|MB_DEFBUTTON2)!=IDNO)
        ExitProcess(4);
    if (MessageBoxW(NULL,L"Unicode \x2603",L"WoW64",MB_OK)!=IDOK)
        ExitProcess(5);
    ExitProcess(42);
}

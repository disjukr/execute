#include <windows.h>

__declspec(dllimport) BOOL WINAPI OrdinalTemporary(const WCHAR *path);

void start(void)
{
    const WCHAR *command = GetCommandLineW();
    while (*command) ++command;
    BOOL configured = command[-1] == '1';
    if (OrdinalTemporary(L"\\relative") || OrdinalTemporary(L"") ||
        OrdinalTemporary(L"D:\\Profile\\Local\\Temp\\..\\outside.txt")) ExitProcess(1);
    if (OrdinalTemporary(L"d:\\Profile\\Local\\TEMP\\missing.txt") != configured ||
        OrdinalTemporary(L"D:\\Profile\\Local\\Temp") != configured) ExitProcess(2);
    if (OrdinalTemporary(L"D:\\Profile\\Local\\Temp-sibling") ||
        OrdinalTemporary(L"C:\\Windows\\Temp\\missing")) ExitProcess(3);
    if (OrdinalTemporary(L"E:\\Data\\flagged.txt") != (command[-1] != '0') ||
        OrdinalTemporary(L"E:\\Data\\ordinary.txt") ||
        OrdinalTemporary(L"E:\\Denied\\unknown.txt")) ExitProcess(4);
    ExitProcess(42);
}

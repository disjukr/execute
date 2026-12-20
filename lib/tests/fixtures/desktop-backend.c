#ifdef TEST_PLUGIN
#include <windows.h>
__declspec(dllimport) int __cdecl _fgetchar(void);

__declspec(dllexport) int WINAPI probe(char command)
{
    if (command=='D') FatalAppExitA(0,"unexpected");
    if (command=='a') return _fgetchar();
    if (command=='t') LoadTypeLib(L"unexpected",NULL);
    return 42;
}
#else
__declspec(dllimport) void start(void);

void entry(void)
{
    start();
}
#endif

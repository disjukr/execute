#ifdef TEST_PLUGIN
#include <windows.h>

__declspec(dllexport) int WINAPI probe(BOOL call)
{
    if (call) FatalAppExitA(0,"unexpected");
    return 42;
}
#else
__declspec(dllimport) void start(void);

void entry(void)
{
    start();
}
#endif

#include <windows.h>

static const WCHAR sample[]={0x0041,0xd83d,0xde00,0xdc00,0x4e2d,0,0x005a};

void start(void)
{
    if (*GetCommandLineW()=='!')
    {
        CharNextW(NULL); /* The Wine helper really reads its argument. */
        ExitProcess(11);
    }
    SetLastError(911);
    if (CharNextW(sample)!=sample+1 ||
        CharNextW(sample+1)!=sample+2 || /* high surrogate advances to low */
        CharNextW(sample+2)!=sample+3 ||
        CharNextW(sample+3)!=sample+4 || /* isolated low surrogate */
        CharNextW(sample+4)!=sample+5 ||
        CharNextW(sample+5)!=sample+5 || GetLastError()!=911) ExitProcess(12);
    ExitProcess(42);
}

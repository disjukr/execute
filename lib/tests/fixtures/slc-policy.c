#include <windows.h>
#include <slerror.h>
__declspec(dllimport) HRESULT WINAPI SLGetWindowsInformationDWORD(LPCWSTR,DWORD *);

void start(void)
{
    DWORD value=0x12345678;
    if (SLGetWindowsInformationDWORD(NULL,&value)!=E_INVALIDARG ||
        SLGetWindowsInformationDWORD(L"Test",NULL)!=E_INVALIDARG ||
        SLGetWindowsInformationDWORD(L"",&value)!=(HRESULT)SL_E_RIGHT_NOT_GRANTED)
        ExitProcess(1);
    if (SLGetWindowsInformationDWORD(L"Unknown-Test-Policy",&value)!=E_FAIL || value!=0x12345678)
        ExitProcess(2);
    ExitProcess(42);
}

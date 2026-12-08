#include <windows.h>
__declspec(dllimport) BOOL WINAPI GetWindowBand(HWND hwnd,DWORD *band);

void start(void)
{
    DWORD band;
    for (UINT_PTR window=1;window<=3;window++) {
        band=0x12345678;
        if (!GetWindowBand((HWND)window,&band) || band!=1) ExitProcess(1);
    }
    band=0x12345678;
    if (GetWindowBand(NULL,&band) || band!=0x12345678 ||
        GetLastError()!=ERROR_INVALID_WINDOW_HANDLE) ExitProcess(2);
    ExitProcess(42);
}

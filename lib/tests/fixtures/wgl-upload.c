/* A software WGL provider uploads the back buffer to a persistent
 * window DC during a swap. No ReleaseDC or WM_PAINT follows the swap. */
#include <windows.h>

#ifdef TEST_WGL_PROVIDER
__declspec(dllexport) BOOL WINAPI wglSwapBuffers(HDC dc)
{
    static int call;
    ++call;
    if (call==2) return TRUE;  /* Driver already presented directly. */
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=2,.biHeight=-2,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    const DWORD pixels[]={0x00ff4000 | (DWORD)call,0x0000ff00,0x000000ff,0x00ffffff};
    if (StretchDIBits(dc,0,0,2,2,0,0,2,2,pixels,&info,DIB_RGB_COLORS,SRCCOPY)!=2) return FALSE;
    SetLastError(0x4321);
    return call!=3;
}
#else
__declspec(dllimport) HDC DisplayDC(HWND,int,int,HMENU);
__declspec(dllimport) HMENU DisplayFreeDC(HDC);
__declspec(dllimport) HDC WINAPI ExecuteBorrowWindowDC(HWND);
__declspec(dllimport) BOOL WINAPI ExecuteReturnWindowDC(HWND,HDC);
void start(void)
{
    HWND hwnd=(HWND)23;
    HDC owner=DisplayDC(hwnd,2,2,NULL);
    if (!owner || !SwapBuffers(owner) || GetLastError()!=0x4321 ||
        GetPixel(owner,0,0)!=RGB(255,64,1)) ExitProcess(11);
    if (!SwapBuffers(owner) || SwapBuffers(owner)) ExitProcess(12);
    HDC borrowed=ExecuteBorrowWindowDC(hwnd);
    if (!borrowed || !SwapBuffers(borrowed) || !ExecuteReturnWindowDC(hwnd,borrowed)) ExitProcess(13);
    DisplayFreeDC(owner);
    ExitProcess(42);
}
#endif

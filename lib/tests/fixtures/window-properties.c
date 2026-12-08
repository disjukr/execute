#include <windows.h>
#include <stdint.h>

#ifdef TEST_WINE_WIN32U
__declspec(dllimport) HANDLE WINAPI NtUserGetProp(HWND,LPCWSTR);
__declspec(dllimport) BOOL WINAPI NtUserSetProp(HWND,LPCWSTR,HANDLE);
__declspec(dllimport) HANDLE WINAPI NtUserRemoveProp(HWND,LPCWSTR);
#define GetPropW NtUserGetProp
#define SetPropW NtUserSetProp
#define RemovePropW NtUserRemoveProp
#endif

static const WCHAR title[]=L"Window Property Probe";
static const WCHAR name[]=L"PrÖp\xD55C";
static const WCHAR lower[]=L"pröp\xD55C";
static HANDLE observed;
static BOOL tracking;
static LRESULT CALLBACK proc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam)
{
    if (message==WM_DESTROY && tracking) observed=GetPropW(hwnd,lower);
    return DefWindowProcW(hwnd,message,wparam,lparam);
}

void WINAPI start(void)
{
    const HANDLE first=(HANDLE)(UINT_PTR)UINT64_C(0xfedc012389abcdef);
    const HANDLE second=(HANDLE)(UINT_PTR)UINT64_C(0x0000000123456789);
    const HANDLE third=(HANDLE)(UINT_PTR)UINT64_C(0x8899aabbccddeeff);
    WNDCLASSW klass={.lpfnWndProc=proc,.lpszClassName=title};
    if (!RegisterClassW(&klass)) ExitProcess(1);
    HWND a=CreateWindowExW(0,title,title,WS_POPUP,10,12,55,48,NULL,NULL,NULL,NULL);
    HWND b=CreateWindowExW(0,title,title,WS_POPUP,81,94,55,48,NULL,NULL,NULL,NULL);
    if (!a || !b || a==b) ExitProcess(2);
    if (!SetPropW(a,name,first) || GetPropW(a,lower)!=first) ExitProcess(3);
    SetLastError(6015);
    if (GetPropW(b,lower) || GetLastError()!=6015) ExitProcess(4);
    if (!SetPropW(b,lower,second) || !SetPropW(a,lower,third) ||
        GetPropW(a,name)!=third || GetPropW(b,name)!=second) ExitProcess(5);
    if (RemovePropW(a,name)!=third || RemovePropW(a,lower) ||
        GetPropW(a,lower) || RemovePropW(b,name)!=second || GetPropW(b,lower)) ExitProcess(6);

    const LPCWSTR ordinal=(LPCWSTR)MAKEINTATOM(120);
    if (!SetPropW(a,ordinal,first) || GetPropW(a,L"#120")!=first ||
        !SetPropW(a,L"#120",second) || RemovePropW(a,ordinal)!=second) ExitProcess(7);
    if (SetPropW(a,L"",first) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        SetPropW(a,NULL,first) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(8);
    const LPCWSTR unreadable=(LPCWSTR)(UINT_PTR)UINT64_C(0x123456789ab);
    if (GetPropW(a,unreadable) || GetLastError()!=ERROR_NOACCESS) ExitProcess(9);
    if (SetPropW((HWND)(UINT_PTR)UINT64_C(0x100000000),name,first) ||
        GetLastError()!=ERROR_INVALID_WINDOW_HANDLE) ExitProcess(10);

    WCHAR long_name[257];
    for (UINT i=0;i<256;i++) long_name[i]=L'q';
    long_name[255]=0;
    if (!SetPropW(a,long_name,first) || GetPropW(a,long_name)!=first ||
        RemovePropW(a,long_name)!=first) ExitProcess(11);
    long_name[255]=L'q';
    long_name[256]=0;
    if (SetPropW(a,long_name,first) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(12);
    if (!SetPropW(a,lower,first)) ExitProcess(13);
    tracking=TRUE;
    if (!DestroyWindow(a) || observed!=first) ExitProcess(14);
    tracking=FALSE;
    if (RemovePropW(a,name) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE) ExitProcess(15);
    a=CreateWindowExW(0,title,title,WS_POPUP,10,12,55,48,NULL,NULL,NULL,NULL);
    if (!a || GetPropW(a,lower) || !DestroyWindow(a) || !DestroyWindow(b)) ExitProcess(16);
    ExitProcess(42);
}

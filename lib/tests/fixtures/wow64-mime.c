#include <windows.h>
#include <urlmon.h>

void start(void)
{
    static BYTE png[] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0 };
    HMODULE urlmon=LoadLibraryW(L"urlmon.dll");
    HRESULT (WINAPI *find)(LPBC,LPCWSTR,void *,DWORD,LPCWSTR,DWORD,LPWSTR *,DWORD)=
        (void *)GetProcAddress(urlmon,"FindMimeFromData");
    if (!find || (void *)find!=(void *)GetProcAddress(urlmon,MAKEINTRESOURCEA(2))) ExitProcess(4);
    WCHAR *type=NULL;
    if (find(NULL,NULL,png,sizeof(png),NULL,0,&type,0)!=S_OK ||
        !type || lstrcmpW(type,L"image/x-png")) ExitProcess(1);
    CoTaskMemFree(type);
    if (find(NULL,L"file:///sample",NULL,0,L"text/plain; charset=utf-8",0,&type,0)!=S_OK ||
        !type || lstrcmpW(type,L"text/plain")) ExitProcess(2);
    CoTaskMemFree(type);
    if (find(NULL,NULL,NULL,0,NULL,0,&type,0)!=E_INVALIDARG) ExitProcess(3);
    FreeLibrary(urlmon);
    ExitProcess(42);
}

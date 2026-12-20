#define COBJMACROS
#include <windows.h>
#include <objbase.h>
#include <shlwapi.h>

#define CHECK(ok,n) do { if (!(ok)) ExitProcess(n); } while (0)

static BOOL equal(const WCHAR *a, const WCHAR *b)
{
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}

void start(void)
{
    HMODULE sh=LoadLibraryW(L"shlwapi.dll");
    HMODULE ole=LoadLibraryW(L"ole32.dll");
    HRESULT (WINAPI *get)(DWORD,IMalloc **)=(void *)GetProcAddress(ole,"CoGetMalloc");
    HRESULT (WINAPI *dup_a)(LPCSTR,LPWSTR *)=(void *)GetProcAddress(sh,"SHStrDupA");
    HRESULT (WINAPI *dup_w)(LPCWSTR,LPWSTR *)=(void *)GetProcAddress(sh,"SHStrDupW");
    HRESULT (WINAPI *str_a)(STRRET *,LPCITEMIDLIST,LPSTR *)=(void *)GetProcAddress(sh,"StrRetToStrA");
    HRESULT (WINAPI *str_w)(STRRET *,LPCITEMIDLIST,LPWSTR *)=(void *)GetProcAddress(sh,"StrRetToStrW");
    HRESULT (WINAPI *buf_a)(STRRET *,LPCITEMIDLIST,LPSTR,UINT)=(void *)GetProcAddress(sh,"StrRetToBufA");
    HRESULT (WINAPI *buf_w)(STRRET *,LPCITEMIDLIST,LPWSTR,UINT)=(void *)GetProcAddress(sh,"StrRetToBufW");
    IMalloc *task=NULL;
    CHECK(get && dup_a && dup_w && str_a && str_w && buf_a && buf_w,1);
    CHECK(get(MEMCTX_TASK,&task)==S_OK && task,2);

    WCHAR *wide=NULL,buf[8];
    CHAR *ansi=NULL,tmp[8];
    STRRET name;
    name.uType=STRRET_WSTR;
    CHECK(dup_w(L"자료 🖼",&name.pOleStr)==S_OK,3);
    CHECK(str_w(&name,NULL,&wide)==S_OK && wide && equal(wide,L"자료 🖼"),4);
    CHECK(IMalloc_GetSize(task,wide)>=sizeof(L"자료 🖼"),5);
    IMalloc_Free(task,wide);
    name.uType=STRRET_WSTR;
    CHECK(dup_a("File",&name.pOleStr)==S_OK && equal(name.pOleStr,L"File"),6);
    CHECK(str_a(&name,NULL,&ansi)==S_OK && ansi && ansi[0]=='F' && ansi[3]=='e' && !ansi[4],7);
    IMalloc_Free(task,ansi);

    name.uType=STRRET_CSTR;
    name.cStr[0]='A'; name.cStr[1]='B'; name.cStr[2]=0;
    CHECK(str_w(&name,NULL,&wide)==S_OK && wide && equal(wide,L"AB"),8);
    IMalloc_Free(task,wide);
    CHECK(buf_a(&name,NULL,tmp,3)==S_OK && tmp[0]=='A' && tmp[1]=='B' && !tmp[2],9);
    BYTE bytes[]={8,0,0,0,'P','D','F',0,0,0};
    name.uType=STRRET_OFFSET;
    name.uOffset=4;
    CHECK(str_a(&name,(LPCITEMIDLIST)bytes,&ansi)==S_OK && ansi && ansi[0]=='P' && ansi[2]=='F' && !ansi[3],10);
    IMalloc_Free(task,ansi);
    CHECK(buf_w(&name,(LPCITEMIDLIST)bytes,buf,4)==S_OK && equal(buf,L"PDF"),11);
    name.uType=STRRET_WSTR;
    CHECK(dup_w(L"한글",&name.pOleStr)==S_OK,12);
    CHECK(buf_w(&name,NULL,buf,3)==S_OK && equal(buf,L"한글"),13);
    name.uType=STRRET_WSTR;
    CHECK(dup_w(L"한글",&name.pOleStr)==S_OK,14);
    buf[2]=0x5555;
    CHECK(buf_w(&name,NULL,buf,2)==E_NOT_SUFFICIENT_BUFFER && !buf[0] && buf[2]==0x5555,15);
    name.uType=12345;
    wide=(LPWSTR)1;
    CHECK(FAILED(str_w(&name,NULL,&wide)) && !wide,16);
    IMalloc_Release(task);
    ExitProcess(42);
}

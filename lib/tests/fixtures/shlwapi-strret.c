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

static void check_colors(HMODULE sh)
{
    void (WINAPI *hls)(COLORREF,WORD *,WORD *,WORD *)=(void *)GetProcAddress(sh,"ColorRGBToHLS");
    COLORREF (WINAPI *rgb)(WORD,WORD,WORD)=(void *)GetProcAddress(sh,"ColorHLSToRGB");
    COLORREF (WINAPI *adjust)(COLORREF,int,BOOL)=(void *)GetProcAddress(sh,"ColorAdjustLuma");
    CHECK(hls && rgb && adjust,80);
    WORD h=0,l=0,s=0;
    COLORREF source=RGB(84,96,128);
    hls(source,&h,&l,&s);
    CHECK(h==149 && l==100 && s==50 && rgb(h,l,s)==RGB(84,97,129),81);
    hls(RGB(128,128,128),&h,NULL,&s);
    CHECK(h==160 && s==0 && rgb(h,120,s)==RGB(127,127,127),82);
    CHECK(adjust(source,0,TRUE)==source && adjust(source,1,FALSE)==RGB(84,97,129),83);
    CHECK(adjust(source,-1,TRUE)==0x806053 && adjust(source,-500,TRUE)==0x40312b &&
          adjust(source,500,TRUE)==0xc5ada5 && adjust(source,130,TRUE)==0x987263,84);
    CHECK(adjust(source,-130,FALSE)==0x58433a && adjust(source,130,FALSE)==0xa48173 &&
          adjust(source,1000,FALSE)==0xffffff && adjust(source,-1000,FALSE)==0,85);
    CHECK(adjust(RGB(255,0,0),1000,TRUE)==RGB(255,1,1),86);
}

static void check_path_strings(HMODULE sh)
{
    LPSTR (WINAPI *extension)(LPCSTR)=(void *)GetProcAddress(sh,"PathFindExtensionA");
    LPWSTR (WINAPI *reverse)(LPCWSTR,LPCWSTR,LPCWSTR)=(void *)GetProcAddress(sh,"StrRStrIW");
    const char path[]="D:\\docs.v2\\novel.tar.gz",none[]="a.b c";
    const WCHAR text[]=L"View view VIEW";
    CHECK(extension && reverse,87);
    CHECK(!extension(NULL) && extension(path)==path+sizeof(path)-4 &&
          extension(none)==none+sizeof(none)-1,88);
    CHECK(reverse(text,NULL,L"vIEw")==text+10 && reverse(text,text+6,L"VIEW")==text+5 &&
          reverse(text,text+5,L"VIEW")==text && !reverse(text,NULL,L""),89);
}

void start(void)
{
    HMODULE sh=LoadLibraryW(L"shlwapi.dll");
    check_colors(sh);
    check_path_strings(sh);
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

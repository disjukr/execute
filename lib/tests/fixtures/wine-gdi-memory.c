#include <windows.h>
#include <intrin.h>
#include <winternl.h>

__declspec(dllimport) LONG WINAPI NtProtectVirtualMemory(HANDLE,void **,SIZE_T *,ULONG,ULONG *);
__declspec(dllimport) BOOL WINAPI NtGdiDeleteObjectApp(HGDIOBJ);

#define CHECK(test, code) do { if (!(test)) return (code); } while (0)

int start(void)
{
    PPEB peb=(PPEB)(ULONG_PTR)__readgsqword(0x60);
    const WCHAR *cmd=peb->ProcessParameters->CommandLine.Buffer;
    while (*cmd && *cmd!='|') ++cmd;
    HDC foreign=NULL;
    if (*cmd=='|' && cmd[1]=='x') {
        ULONG_PTR value=0;
        for (cmd+=2; *cmd>='0' && *cmd<='9'; ++cmd) value=value*10+*cmd-'0';
        foreign=(HDC)value;
    }
    HDC dc=CreateCompatibleDC(NULL);
    CHECK(dc,1);
    if (*cmd=='|' && cmd[1]=='e') return (DWORD)(ULONG_PTR)dc;
    CHECK(GetObjectType(dc)==OBJ_MEMDC && GetMapMode(dc)==MM_TEXT,2);
    HGDIOBJ stock=GetStockObject(20); /* pinned Wine DEFAULT_BITMAP */
    CHECK(stock && GetObjectType(stock)==OBJ_BITMAP && LOWORD(stock)==52,3);
    const unsigned char *entries=*(void *const *)((const char *)peb+0xf8);
    void *table=(void *)entries;
    SIZE_T size=4096;
    ULONG old=0;
    CHECK(table && NtProtectVirtualMemory((HANDLE)(LONG_PTR)-1,&table,&size,PAGE_READWRITE,&old)<0,4);
    CHECK(!foreign || (foreign!=dc && !CreateCompatibleDC(foreign) &&
          !NtGdiDeleteObjectApp(foreign) && !entries[24*LOWORD(foreign)+14]),5);
    CHECK(!CreateCompatibleDC((HDC)(ULONG_PTR)0x1234) && NtGdiDeleteObjectApp(stock),6);
    HDC child=CreateCompatibleDC(dc);
    CHECK(child && child!=dc && GetObjectType(child)==OBJ_MEMDC && GetMapMode(child)==MM_TEXT,7);
    CHECK(DeleteDC(dc) && !entries[24*LOWORD(dc)+14] && !NtGdiDeleteObjectApp(dc) &&
          !CreateCompatibleDC(dc),8);
    HDC recycled=CreateCompatibleDC(child);
    CHECK(recycled && recycled!=dc && LOWORD(recycled)==LOWORD(dc) &&
          GetObjectType(recycled)==OBJ_MEMDC && !NtGdiDeleteObjectApp(dc),9);
    CHECK(DeleteDC(child) && DeleteDC(recycled) && !entries[24*LOWORD(recycled)+14],10);
    CHECK(GetStockObject(20)==stock && GetObjectType(stock)==OBJ_BITMAP,11);
    return 42;
}

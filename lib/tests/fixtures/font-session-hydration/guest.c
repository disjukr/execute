#include <windows.h>

#ifndef FONT_SESSION_ATTACH
__declspec(dllimport) INT WINAPI FixtureHydrateFontCatalog(void);
__declspec(dllimport) UINT WINAPI FixtureDropFontCatalog(void);
#endif

#ifdef CONTROLLER
void start(void)
{
    const WCHAR *requested=GetCommandLineW();
    WCHAR command[2]={requested && requested[0]==L'S' ? L'S' : L'F',0};
    STARTUPINFOW startup={.cb=sizeof(startup)};
    DWORD first_pid=0;
    for (UINT i=0;i<2;i++) {
        PROCESS_INFORMATION child;
        DWORD code=0;
        if (!CreateProcessW(L"C:\\FontJob\\consumer.exe",command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&child))
            ExitProcess(50);
        if (!child.dwProcessId || child.dwProcessId==first_pid) ExitProcess(51);
        if (!i) first_pid=child.dwProcessId;
        if (WaitForSingleObject(child.hProcess,INFINITE)!=WAIT_OBJECT_0 ||
            !GetExitCodeProcess(child.hProcess,&code) ||
            !CloseHandle(child.hThread) || !CloseHandle(child.hProcess)) ExitProcess(52);
        if (code!=42) ExitProcess(code+100);
        /* The second actual process is not spawned until the first has
         * verified, detached, and exited; its per-process catalog is fresh. */
    }
    ExitProcess(42);
}
#else
static const WCHAR private_path[]=L"C:\\FontJob\\ExplicitPrivate.ttf",
                   lease_path[]=L"C:\\FontJob\\FixtureLease";
struct inventory {UINT private_rows,primary_rows,peer_rows;};
static BOOL same(const WCHAR *left,const WCHAR *right)
{
    while (*left && *left==*right) {++left;++right;}
    return *left==*right;
}
static INT CALLBACK count_face(const LOGFONTW *lf,const TEXTMETRICW *tm,DWORD type,LPARAM arg)
{
    struct inventory *seen=(struct inventory *)arg;
    if (type!=TRUETYPE_FONTTYPE || tm->tmHeight!=37) ExitProcess(1);
    if (same(lf->lfFaceName,L"Execute Private")) seen->private_rows++;
    else if (same(lf->lfFaceName,L"테스트 Sans")) seen->primary_rows++;
    else if (same(lf->lfFaceName,L"Execute Peer")) seen->peer_rows++;
    else ExitProcess(2);
    return 7;
}
static void inventory(HDC dc,UINT private,UINT primary,UINT peer)
{
    struct inventory seen={0};
    if (EnumFontFamiliesExW(dc,NULL,count_face,(LPARAM)&seen,0)!=(private+primary+peer ? 7 : 1) ||
        seen.private_rows!=private || seen.primary_rows!=primary || seen.peer_rows!=peer) ExitProcess(3);
}
static BOOL measured(HDC dc)
{
    TEXTMETRICW metrics;
    SIZE size;
    return GetTextMetricsW(dc,&metrics) && metrics.tmHeight==23 &&
           GetTextExtentPoint32W(dc,L"A한",2,&size) && size.cx==23 && size.cy==23;
}
static void observe(const WCHAR *path)
{
    HANDLE handle=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (handle==INVALID_HANDLE_VALUE || !CloseHandle(handle)) ExitProcess(4);
}
void start(void)
{
    const WCHAR *command=GetCommandLineW();
    BOOL expected=command && command[0]==L'S';
#ifdef FONT_SESSION_ATTACH
    observe(L"C:\\FontJob\\AppStarted");
#endif
    HDC dc=CreateCompatibleDC(NULL);
    if (!dc) ExitProcess(5);
#ifdef FONT_SESSION_ATTACH
    inventory(dc,0,expected ? 2 : 0,expected ? 2 : 0);
#else
    inventory(dc,0,0,0);
#endif
    if (AddFontResourceExW(private_path,FR_PRIVATE,NULL)!=1) ExitProcess(6);
#ifdef FONT_SESSION_ATTACH
    inventory(dc,2,expected ? 2 : 0,expected ? 2 : 0);
#else
    inventory(dc,2,0,0);
#endif
    const LOGFONTW ordinary={.lfHeight=-20,.lfCharSet=HANGEUL_CHARSET,.lfFaceName=L"Execute Private"};
    const LOGFONTW catalog={.lfHeight=-20,.lfCharSet=HANGEUL_CHARSET,.lfFaceName=L"테스트 Sans"};
    HFONT private_font=CreateFontIndirectW(&ordinary),catalog_font=CreateFontIndirectW(&catalog);
    HGDIOBJ old=private_font ? SelectObject(dc,private_font) : NULL;
    if (!old || !catalog_font || !measured(dc)) ExitProcess(7);
#ifdef FONT_SESSION_ATTACH
    if (SelectObject(dc,catalog_font)!=private_font || measured(dc)!=expected ||
        RemoveFontResourceExW(lease_path,FR_PRIVATE,NULL) ||
        SelectObject(dc,private_font)!=catalog_font || !measured(dc) ||
        !RemoveFontResourceExW(private_path,FR_PRIVATE,NULL) ||
        !measured(dc) || SelectObject(dc,old)!=private_font ||
        !DeleteObject(private_font) || !DeleteObject(catalog_font))
        ExitProcess(11);
    inventory(dc,0,expected ? 2 : 0,expected ? 2 : 0);
    if (!DeleteDC(dc)) ExitProcess(12);
#else
    for (UINT i=0;i<2;i++) {
        if (FixtureHydrateFontCatalog()!=expected || !measured(dc) ||
            RemoveFontResourceExW(lease_path,FR_PRIVATE,NULL) ||
            RemoveFontResourceExW(lease_path,FR_PRIVATE|0x80000000u,NULL) ||
            RemoveFontMemResourceEx(NULL)) ExitProcess(8);
        inventory(dc,2,expected ? 2 : 0,expected ? 2 : 0);
    }
    if (SelectObject(dc,catalog_font)!=private_font || measured(dc)!=expected ||
        FixtureDropFontCatalog()!=(expected ? 2u : 0u) || measured(dc)!=expected ||
        FixtureDropFontCatalog()!=0) ExitProcess(9);
    inventory(dc,2,0,0);
    if (SelectObject(dc,catalog_font)!=catalog_font || measured(dc) ||
        SelectObject(dc,private_font)!=catalog_font || !measured(dc) ||
        !RemoveFontResourceExW(private_path,FR_PRIVATE,NULL) ||
        !measured(dc) || SelectObject(dc,old)!=private_font ||
        !DeleteObject(private_font) || !DeleteObject(catalog_font) || !DeleteDC(dc)) ExitProcess(10);
#endif
    observe(L"C:\\FontJob\\ConsumerDone");
    ExitProcess(42);
}
#endif

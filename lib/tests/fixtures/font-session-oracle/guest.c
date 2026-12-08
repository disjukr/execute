#include <windows.h>

/* Standalone AMD64 fixture: the two consumer processes have independent GDI
 * registries and explicitly hydrate from the same published immutable bytes.
 * The status file is a test latch, not a proposed Windows API or transport. */
#if !defined(CONTROLLER)
static const WCHAR family[]=L"테스트 Sans";
static void ack(const WCHAR *path)
{
    HANDLE handle=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (handle==INVALID_HANDLE_VALUE || !CloseHandle(handle)) ExitProcess(9);
}

static INT CALLBACK count_face(const LOGFONTW *lf,const TEXTMETRICW *tm,DWORD type,LPARAM arg)
{
    UINT *count=(UINT *)arg;
    for (UINT i=0;i<sizeof(family)/sizeof(*family);++i)
        if (lf->lfFaceName[i]!=family[i]) ExitProcess(10);
    if (type!=TRUETYPE_FONTTYPE || tm->tmHeight!=37) ExitProcess(11);
    ++*count;
    return 7;
}

static UINT font_count(HDC dc)
{
    UINT count=0;
    INT result=EnumFontFamiliesExW(dc,NULL,count_face,(LPARAM)&count,0);
    if (result!=(count ? 7 : 1)) ExitProcess(12);
    return count;
}

static BOOL verify_hydrated_font(HDC dc,const WCHAR *path)
{
    if (!AddFontResourceExW(path,FR_PRIVATE,NULL)) return FALSE;
    LOGFONTW lf={.lfHeight=-20,.lfCharSet=HANGEUL_CHARSET,.lfFaceName=L"테스트 Sans"};
    HFONT font=CreateFontIndirectW(&lf);
    HGDIOBJ old=font ? SelectObject(dc,font) : NULL;
    TEXTMETRICW metrics;
    SIZE size;
    if (!old || font_count(dc)!=2 || !GetTextMetricsW(dc,&metrics) ||
        metrics.tmHeight!=23 || metrics.tmCharSet!=HANGEUL_CHARSET ||
        !GetTextExtentPoint32W(dc,L"A한",2,&size) || size.cx!=23 || size.cy!=23 ||
        SelectObject(dc,old)!=font || !DeleteObject(font)) ExitProcess(13);
    return TRUE;
}
#endif

#ifdef CONTROLLER
void start(void)
{
    const WCHAR *command=GetCommandLineW();
    DWORD expected=command && command[0]==L'S' ? 42 : 21;
    PROCESS_INFORMATION children[3];
    STARTUPINFOW startup={.cb=sizeof(startup)};
    const WCHAR *paths[]={L"C:\\FontJob\\consumer.exe",L"C:\\FontJob\\consumer.exe",
                          L"C:\\FontJob\\producer.exe"};
    for (UINT i=0;i<3;i++)
        if (!CreateProcessW(paths[i],NULL,NULL,NULL,FALSE,0,NULL,NULL,&startup,&children[i]))
            ExitProcess(14+i);
    for (UINT i=0;i<3;i++) {
        if (!children[i].dwProcessId) ExitProcess(30);
        for (UINT j=0;j<i;j++)
            if (children[j].dwProcessId==children[i].dwProcessId) ExitProcess(30);
    }
    for (UINT i=0;i<3;i++) {
        DWORD code=0;
        if (WaitForSingleObject(children[i].hProcess,INFINITE)!=WAIT_OBJECT_0 ||
            !GetExitCodeProcess(children[i].hProcess,&code) ||
            !CloseHandle(children[i].hThread) || !CloseHandle(children[i].hProcess))
            ExitProcess(17+i);
        if (code!=expected) ExitProcess(code+100);
    }
    ExitProcess(42);
}
#elif defined(PRODUCER)
void start(void)
{
    HDC dc=CreateCompatibleDC(NULL);
    if (!dc || font_count(dc)) ExitProcess(23);
    const WCHAR path[]=L"C:\\FontJob\\AuthorizedStage.ttf";
    BOOL ready=verify_hydrated_font(dc,path);
    if (ready) {
        if (!DeleteDC(dc)) ExitProcess(24);
        ack(L"C:\\FontJob\\producer-consumable");
    } else {
        if (font_count(dc) || !DeleteDC(dc)) ExitProcess(25);
        ack(L"C:\\FontJob\\producer-failed");
    }
    ExitProcess(ready ? 42 : 21);
}
#else
void start(void)
{
    HDC dc=CreateCompatibleDC(NULL);
    if (!dc || font_count(dc)) ExitProcess(26);
    HANDLE event=CreateFileW(L"C:\\FontJob\\FixtureWait",GENERIC_READ,FILE_SHARE_READ,
                             NULL,OPEN_EXISTING,0,NULL);
    BYTE code=0;
    DWORD count=0;
    if (event==INVALID_HANDLE_VALUE || !ReadFile(event,&code,1,&count,NULL) ||
        count!=1 || !CloseHandle(event) || font_count(dc)) ExitProcess(27);
    const WCHAR path[]=L"C:\\FontJob\\Published.ttf";
    if (code=='F' || code=='A') {
        if (AddFontResourceExW(path,FR_PRIVATE,NULL) || !DeleteDC(dc)) ExitProcess(28);
        ack(L"C:\\FontJob\\consumer-no-font");
        ExitProcess(21);
    }
    if (code!='R' || !verify_hydrated_font(dc,path) ||
        !RemoveFontResourceExW(path,FR_PRIVATE,NULL) || font_count(dc) || !DeleteDC(dc))
        ExitProcess(29);
    ack(L"C:\\FontJob\\consumer-consumable");
    ExitProcess(42);
}
#endif

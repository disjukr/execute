#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <stdarg.h>

#define IMPORT __declspec(dllimport)
typedef struct { char *ptr; int count; char *base; int flags,fd,ch,size; char *temp; } old_file;
IMPORT old_file *__iob_func(void);
IMPORT old_file *fopen(const char *,const char *);
IMPORT int fprintf(old_file *,const char *,...);
IMPORT int fclose(old_file *);
IMPORT int fflush(old_file *);
IMPORT int ferror(old_file *);
IMPORT int fseek(old_file *,long,int);
IMPORT char *fgets(char *,int,old_file *);
IMPORT int sscanf(const char *,const char *,...);
IMPORT int _vscwprintf(const WCHAR *,va_list);
IMPORT int _vsnwprintf_s(WCHAR *,size_t,size_t,const WCHAR *,va_list);

static BOOL format(WCHAR *out,const WCHAR *pattern,...)
{
    va_list ap;
    va_start(ap,pattern);
    int n=_vscwprintf(pattern,ap);
    va_end(ap);
    va_start(ap,pattern);
    int written=_vsnwprintf_s(out,32,31,pattern,ap);
    va_end(ap);
    return n==written && written==7;
}
void start(void)
{
    HMODULE comctl=LoadLibraryA("comctl32.dll");
    typedef BOOL (WINAPI *init_t)(const INITCOMMONCONTROLSEX *);
    init_t init=(init_t)GetProcAddress(comctl,"InitCommonControlsEx");
    INITCOMMONCONTROLSEX info={0,ICC_WIN95_CLASSES};
    if (!init || init(NULL) || init(&info)) ExitProcess(1);
    info.dwSize=sizeof(info);
    if (!init(&info)) ExitProcess(2);

    char temp[MAX_PATH],text[64];
    WCHAR out[32];
    DWORD n=GetTempPathA(sizeof(temp),temp);
    if (!n || n>=sizeof(temp) || temp[n-1]!='\\' || GetTempPathA(0,NULL)!=n+1) ExitProcess(3);
    if (!SetEnvironmentVariableA("GUEST_DIAG","ready") ||
        GetEnvironmentVariableA("GUEST_DIAG",text,sizeof(text))!=5 || strcmp(text,"ready") ||
        !SetEnvironmentVariableA("GUEST_DIAG",NULL)) ExitProcess(4);
    if (!format(out,L"%s %d",L"test",42) || out[0]!='t' || out[6]!='2' || out[7]) ExitProcess(5);
    old_file *std=__iob_func();
    if (!std || std[0].fd!=0 || std[1].fd!=1 || std[2].fd!=2 ||
        ferror(std+1) || ferror(std+2) || fflush(std+1)) ExitProcess(6);

    old_file *file=fopen("report.txt","w+b");
    if (!file) ExitProcess(7);
    if (fprintf(file,"frames %d\n",42)!=10 || fflush(file) || fseek(file,0,0)) ExitProcess(8);
    int frames=0;
    if (fgets(text,sizeof(text),file)!=text || strcmp(text,"frames 42\n") ||
        sscanf(text,"frames %d",&frames)!=1 || frames!=42 || fclose(file)) ExitProcess(9);
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!MoveFileExA("report.txt","final.txt",0) ||
        !GetFileAttributesExA("final.txt",GetFileExInfoStandard,&data) ||
        data.nFileSizeLow!=10 || !DeleteFileA("final.txt")) ExitProcess(10);
    HCURSOR cursor=LoadCursorA(NULL,MAKEINTRESOURCEA(32512));
    if (!cursor || cursor!=LoadCursorW(NULL,MAKEINTRESOURCEW(32512))) ExitProcess(11);
    WNDCLASSEXA wc={.cbSize=sizeof(wc),.lpfnWndProc=DefWindowProcA,.hCursor=cursor,
        .hInstance=GetModuleHandleA(NULL),.lpszClassName="DesktopAnsi"};
    if (!RegisterClassExA(&wc)) ExitProcess(12);
    RECT rc={0,0,320,240},ex=rc;
    if (!AdjustWindowRect(&rc,WS_OVERLAPPEDWINDOW,FALSE) ||
        !AdjustWindowRectEx(&ex,WS_OVERLAPPEDWINDOW,FALSE,0) ||
        rc.left!=ex.left || rc.right!=ex.right || rc.top!=ex.top || rc.bottom!=ex.bottom) ExitProcess(13);
    HMONITOR monitor=MonitorFromPoint((POINT){0,0},MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXA mi={.cbSize=sizeof(mi)};
    if (!monitor || !GetMonitorInfoA(monitor,(MONITORINFO *)&mi) ||
        !mi.szDevice[0] || mi.rcMonitor.right<=mi.rcMonitor.left) ExitProcess(14);

    HWND hwnd=CreateWindowExA(0,wc.lpszClassName,"Test",WS_OVERLAPPEDWINDOW,0,0,320,240,NULL,NULL,wc.hInstance,NULL);
    if (!hwnd || FindWindowA("DesktopAnsi","Test")!=hwnd ||
        FindWindowExA(NULL,NULL,NULL,"Test")!=hwnd) ExitProcess(22);
    char bounded[5];
    if (lstrcpynA(bounded,"ABCDE",sizeof(bounded))!=bounded || strcmp(bounded,"ABCD")) ExitProcess(24);
    HFONT font=CreateFontA(16,0,0,0,400,0,0,0,DEFAULT_CHARSET,0,0,0,0,"Arial");
    LOGFONTW lf;
    if (!font || GetObjectW(font,sizeof(lf),&lf)!=sizeof(lf) ||
        lf.lfHeight!=16 || lf.lfFaceName[0]!='A' || lf.lfFaceName[4]!='l' || !DeleteObject(font)) ExitProcess(25);
    HDC dc=GetDC(hwnd);
    SIZE size={1,1};
    if (!dc || !GetTextExtentPoint32A(dc,"",0,&size) || size.cx || size.cy ||
        GetTextExtentPoint32A(dc,NULL,2,&size) || GetTextExtentPoint32A(dc,"test",-1,&size)) ExitProcess(26);
    ReleaseDC(hwnd,dc);
    MSG msg;
    if (PeekMessageA(&msg,NULL,WM_CHAR,WM_CHAR,PM_NOREMOVE)) ExitProcess(21);
    if (!PostMessageA(hwnd,WM_CHAR,'A',37)) ExitProcess(15);
    if (!PeekMessageA(&msg,NULL,WM_CHAR,WM_CHAR,PM_NOREMOVE)) ExitProcess(17);
    if (msg.wParam!='A') ExitProcess(18);
    if (!PeekMessageA(&msg,hwnd,WM_CHAR,WM_CHAR,PM_REMOVE) || msg.wParam!='A' || msg.lParam!=37) ExitProcess(19);
    if (PeekMessageA(&msg,NULL,WM_CHAR,WM_CHAR,PM_REMOVE)) ExitProcess(20);
    PostQuitMessage(73);
    if (GetMessageA(&msg,NULL,0,0) || msg.message!=WM_QUIT || msg.wParam!=73) ExitProcess(16);
    if (!DestroyWindow(hwnd)) ExitProcess(23);
    ExitProcess(42);
}

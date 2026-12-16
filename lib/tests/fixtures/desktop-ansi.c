#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <stdarg.h>
#include <initguid.h>
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>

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
static BOOL CALLBACK count_device(const DIDEVICEINSTANCEA *device,void *arg)
{
    if (device->dwSize!=sizeof(*device) || !device->tszInstanceName[0]) ExitProcess(55);
    DWORD type=GET_DIDEVICE_TYPE(device->dwDevType);
    if (type==DI8DEVTYPE_KEYBOARD) *(UINT *)arg|=1;
    if (type==DI8DEVTYPE_MOUSE) *(UINT *)arg|=2;
    return DIENUM_CONTINUE;
}
static void check_direct_input(HWND window)
{
    HMODULE module=LoadLibraryW(L"dinput8.dll");
    __typeof__(&DirectInput8Create) create=(void *)GetProcAddress(module,"DirectInput8Create");
    IDirectInput8A *input=NULL;
    IDirectInput8W *wide=NULL;
    UINT seen=0;
    if (!create || create(GetModuleHandleW(NULL),0x700,&IID_IDirectInput8A,(void **)&input,NULL)!=DIERR_BETADIRECTINPUTVERSION ||
        input || create(GetModuleHandleW(NULL),0x800,&IID_IDirectInput8A,(void **)&input,NULL)!=DI_OK ||
        IDirectInput8_QueryInterface(input,&IID_IDirectInput8W,(void **)&wide)!=DI_OK ||
        IDirectInput8_EnumDevices(input,DI8DEVCLASS_ALL,count_device,&seen,DIEDFL_ATTACHEDONLY)!=DI_OK ||
        seen!=3 || IDirectInput8_GetDeviceStatus(wide,&GUID_SysKeyboard)!=DI_OK)
        ExitProcess(56);
    IDirectInputDevice8A *device;
    DIDEVCAPS caps={sizeof(caps)};
    DIDEVICEINSTANCEA identity={sizeof(identity)};
    DIOBJECTDATAFORMAT key={&GUID_Key,0,DIDFT_BUTTON|DIDFT_MAKEINSTANCE(DIK_A),0};
    DIDATAFORMAT format={sizeof(format),sizeof(key),DIDF_RELAXIS,1,1,&key};
    BYTE state=0xff;
    DIPROPDWORD size={{sizeof(size),sizeof(size.diph),0,DIPH_DEVICE},8};
    DIDEVICEOBJECTDATA events[3];
    DWORD n=3;
    if (IDirectInput8_CreateDevice(input,&GUID_SysKeyboard,&device,NULL)!=DI_OK ||
        IDirectInputDevice8_GetCapabilities(device,&caps)!=DI_OK || !caps.dwButtons ||
        IDirectInputDevice8_GetDeviceInfo(device,&identity)!=DI_OK || !identity.tszProductName[0] ||
        IDirectInputDevice8_SetCooperativeLevel(device,window,DISCL_BACKGROUND|DISCL_NONEXCLUSIVE)!=DI_OK ||
        IDirectInputDevice8_GetDeviceState(device,1,&state)!=DIERR_NOTACQUIRED ||
        IDirectInputDevice8_SetDataFormat(device,&format)!=DI_OK ||
        IDirectInputDevice8_GetDeviceData(device,sizeof(*events),events,&n,0)!=DIERR_NOTBUFFERED ||
        IDirectInputDevice8_SetProperty(device,DIPROP_BUFFERSIZE,&size.diph)!=DI_OK ||
        IDirectInputDevice8_GetDeviceData(device,sizeof(*events),events,&n,0)!=DIERR_NOTACQUIRED ||
        IDirectInputDevice8_Acquire(device)!=DI_OK || IDirectInputDevice8_Acquire(device)!=S_FALSE ||
        IDirectInputDevice8_SetDataFormat(device,&format)!=DIERR_ACQUIRED ||
        IDirectInputDevice8_GetDeviceState(device,1,&state)!=DI_OK || (state&0x7f) ||
        IDirectInputDevice8_SetProperty(device,DIPROP_BUFFERSIZE,&size.diph)!=DIERR_ACQUIRED)
        ExitProcess(57);
    size.dwData=0;
    if (IDirectInputDevice8_GetProperty(device,DIPROP_BUFFERSIZE,&size.diph)!=DI_OK ||
        size.dwData!=8) ExitProcess(59);
    ShowWindow(window,SW_SHOW);
    DWORD start=GetTickCount();
    do {
        n=3;
        if (IDirectInputDevice8_GetDeviceData(device,sizeof(*events),events,&n,DIGDD_PEEK)!=DI_OK ||
            GetTickCount()-start>10000) ExitProcess(60);
        if (n<2) Sleep(10);
    } while (n<2);
    if (n!=2 || events[0].dwOfs || events[0].dwData!=0x80 || events[1].dwOfs || events[1].dwData ||
        events[0].dwSequence>=events[1].dwSequence ||
        (LONG)(events[1].dwTimeStamp-events[0].dwTimeStamp)<0 ||
        (LONG)(GetTickCount()-events[1].dwTimeStamp)<0) ExitProcess(61);
    DWORD sequence=events[1].dwSequence;
    n=1;
    if (IDirectInputDevice8_GetDeviceData(device,sizeof(*events),NULL,&n,0)!=DI_OK || n!=1 ||
        IDirectInputDevice8_GetDeviceData(device,sizeof(*events),events,&n,0)!=DI_OK || n!=1 ||
        events[0].dwSequence!=sequence || events[0].dwData ||
        IDirectInputDevice8_GetDeviceData(device,sizeof(*events),events,&n,0)!=DI_OK || n ||
        IDirectInputDevice8_Unacquire(device)!=DI_OK || IDirectInputDevice8_Release(device)!=0)
        ExitProcess(62);
    if (IDirectInput8_Release(wide)!=1 || IDirectInput8_Release(input)!=0) ExitProcess(58);
}
static void check_game_shell(void)
{
    static const GUID cls={0x9a5ea990,0x3034,0x4d6f,{0x91,0x28,0x01,0xf3,0xc6,0x10,0x22,0xbc}};
    static const GUID explorer={0xe7b2fb72,0xd728,0x49b3,{0xa5,0xf2,0x18,0xeb,0xf5,0xf1,0x34,0x9e}};
    static const GUID explorer2={0x86874aa7,0xa1ed,0x450d,{0xa7,0xeb,0xb8,0x9e,0x20,0xb2,0xff,0xf3}};
    static const GUID windows={0xf38bf404,0x1d43,0x42f2,{0x93,0x05,0x67,0xde,0x0b,0x28,0xfc,0x23}};
    HMODULE com=LoadLibraryW(L"combase.dll"), shell=LoadLibraryW(L"shell32.dll");
    __typeof__(&CoInitializeEx) init=(void *)GetProcAddress(com,"CoInitializeEx");
    __typeof__(&CoCreateInstance) create=(void *)GetProcAddress(com,"CoCreateInstance");
    __typeof__(&CoUninitialize) uninit=(void *)GetProcAddress(com,"CoUninitialize");
    HRESULT (WINAPI *folder)(const GUID *,DWORD,HANDLE,WCHAR *,DWORD)=(void *)GetProcAddress(shell,"SHGetFolderPathEx");
    if (!init || !create || !uninit || !folder || FAILED(init(NULL,COINIT_APARTMENTTHREADED))) ExitProcess(27);
    IUnknown *one,*two,*roundtrip;
    if (create(&cls,NULL,CLSCTX_INPROC_SERVER,&explorer,(void **)&one)!=S_OK ||
        IUnknown_QueryInterface(one,&explorer2,(void **)&two)!=S_OK ||
        IUnknown_QueryInterface(two,&explorer,(void **)&roundtrip)!=S_OK || roundtrip!=one)
        ExitProcess(28);
    IUnknown_Release(roundtrip);
    IUnknown_Release(two);
    if (IUnknown_Release(one)!=0) ExitProcess(29);
    WCHAR path[MAX_PATH]={L'x'};
    if (folder(&windows,0x4000,NULL,path,1)!=HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) ||
        path[0]!=L'x' || folder(&windows,0x4000,NULL,path,MAX_PATH)!=S_OK ||
        path[0]!=L'C' || path[1]!=L':' || path[2]!=L'\\' || !path[3]) ExitProcess(30);
    uninit();
}

void start(void)
{
    check_game_shell();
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
        data.nFileSizeLow!=10 ||
        !SetFileAttributesA("final.txt",FILE_ATTRIBUTE_READONLY) ||
        GetFileAttributesA("final.txt")!=GetFileAttributesW(L"final.txt") ||
        !(GetFileAttributesA("final.txt")&FILE_ATTRIBUTE_READONLY) ||
        !SetFileAttributesA("final.txt",FILE_ATTRIBUTE_NORMAL) ||
        GetFileAttributesA("final.txt")&FILE_ATTRIBUTE_READONLY || !DeleteFileA("final.txt")) ExitProcess(10);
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
    check_direct_input(hwnd);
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
    const LPARAM tag=(LPARAM)0x1234567876543210ULL;
    SetLastError(0x1234);
    if (SetMessageExtraInfo(tag) || GetMessageExtraInfo()!=tag || GetLastError()!=0x1234 ||
        SetMessageExtraInfo(91)!=tag) ExitProcess(27);
    if (PeekMessageA(&msg,NULL,WM_CHAR,WM_CHAR,PM_NOREMOVE) || GetMessageExtraInfo()!=91) ExitProcess(21);
    if (!PostMessageA(hwnd,WM_CHAR,'A',37)) ExitProcess(15);
    if (!PeekMessageA(&msg,NULL,WM_CHAR,WM_CHAR,PM_NOREMOVE)) ExitProcess(17);
    if (msg.wParam!='A' || GetMessageExtraInfo()) ExitProcess(18);
    if (!PeekMessageA(&msg,hwnd,WM_CHAR,WM_CHAR,PM_REMOVE) || msg.wParam!='A' || msg.lParam!=37) ExitProcess(19);
    if (PeekMessageA(&msg,NULL,WM_CHAR,WM_CHAR,PM_REMOVE)) ExitProcess(20);
    PostQuitMessage(73);
    if (GetMessageA(&msg,NULL,0,0) || msg.message!=WM_QUIT || msg.wParam!=73) ExitProcess(16);
    if (!DestroyWindow(hwnd)) ExitProcess(23);
    ExitProcess(42);
}

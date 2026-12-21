#include <windows.h>
#include "stock-window-probe.h"
#include <commctrl.h>
#include <shlobj.h>
#include <wtsapi32.h>
#include <wintrust.h>
#include <softpub.h>
#include "user32-update-region-probe.h"
#include "user32-scroll-probe.h"

static FARPROC required(HMODULE module,const char *name)
{
    FARPROC proc=GetProcAddress(module,name);
    if (!proc) ExitProcess(46000);
    return proc;
}
#include "imm32-probe.h"

static const WCHAR font_path[]=L"D:\\Resources\\font.ttf";

static INT CALLBACK font_callback(const LOGFONTW *log,const TEXTMETRICW *metric,DWORD type,LPARAM param)
{
    const NEWTEXTMETRICEXW *extended=(const NEWTEXTMETRICEXW *)metric;
    if (type!=TRUETYPE_FONTTYPE || log->lfFaceName[0]!=0xd14c || log->lfHeight!=metric->tmHeight ||
        log->lfCharSet!=metric->tmCharSet || extended->ntmTm.ntmSizeEM!=1000 ||
        !(extended->ntmFontSig.fsCsb[0]&(1u<<19))) ExitProcess(92);
    UINT *seen=(UINT *)param;
    if (!*seen && !RemoveFontResourceExW(font_path,FR_PRIVATE,NULL)) ExitProcess(93);
    *seen|=log->lfCharSet==HANGEUL_CHARSET ? 2 : 1;
    return 7;
}

static void check_font_callbacks(void)
{
    HDC dc=CreateCompatibleDC(NULL);
    UINT seen=0;
    if (!dc || AddFontResourceExW(font_path,FR_PRIVATE,NULL)!=1 ||
        EnumFontFamiliesExW(dc,NULL,font_callback,(LPARAM)&seen,0)!=7 || seen!=3 ||
        EnumFontsW(dc,NULL,font_callback,(LPARAM)&seen)!=1 || !DeleteDC(dc)) ExitProcess(94);
}

static void check_resources(void)
{
    static const WCHAR name[]=L"D:\\Resources\\wow64-modal.exe";
    HMODULE trust=LoadLibraryW(L"wintrust.dll");
    LONG (WINAPI *verify)(HWND,GUID *,void *)=(void *)required(trust,"WinVerifyTrust");
    GUID action=WINTRUST_ACTION_GENERIC_VERIFY_V2;
    WINTRUST_FILE_INFO file_info={.cbStruct=sizeof(file_info),.pcwszFilePath=name};
    WINTRUST_DATA policy={.cbStruct=sizeof(policy),.dwUIChoice=WTD_UI_NONE,
        .dwUnionChoice=WTD_CHOICE_FILE,.pFile=&file_info,.dwStateAction=WTD_STATEACTION_VERIFY};
    if (verify(NULL,&action,&policy)!=TRUST_E_NOSIGNATURE || GetLastError()!=TRUST_E_NOSIGNATURE ||
        policy.hWVTStateData) ExitProcess(87);
    policy.dwStateAction=WTD_STATEACTION_CLOSE;
    if (verify(NULL,&action,&policy) || !FreeLibrary(trust)) ExitProcess(88);
    if (LoadLibraryW(L"fixed-lang.dll")) ExitProcess(75);
    HMODULE lang=LoadLibraryW(L"move-lang.dll");
    WCHAR resource[6];
    if (!lang || (ULONG_PTR)lang==0x400000 || LoadStringW(lang,103,resource,6)!=5 ||
        resource[4]!=0xd55c || !FreeLibrary(lang)) ExitProcess(76);
    WIN32_FIND_DATAW data;
    HANDLE found=FindFirstFileExW(name,FindExInfoBasic,&data,FindExSearchNameMatch,NULL,FIND_FIRST_EX_LARGE_FETCH);
    if (found==INVALID_HANDLE_VALUE || !data.nFileSizeLow || !FindClose(found)) ExitProcess(73);
    char full[MAX_PATH];
    struct { char *part; UINT guard; } file={NULL,42};
    if (!GetFullPathNameA("D:\\Resources\\wow64-modal.exe",MAX_PATH,full,&file.part) ||
        !file.part || file.guard!=42 || lstrcmpA(file.part,"wow64-modal.exe")) ExitProcess(74);
    for (int i=0;i<2;i++) {
        HMODULE map=LoadLibraryExW(name,NULL,i ? LOAD_LIBRARY_AS_IMAGE_RESOURCE : LOAD_LIBRARY_AS_DATAFILE);
        if (((UINT_PTR)map&3)!=(UINT)i+1) ExitProcess(59);
        struct { const WCHAR *str; UINT guard; } value={NULL,300};
        WCHAR wide[6];
        char narrow[5];
        if (LoadStringW(map,103,(WCHAR *)&value.str,0)!=5 || !value.str || value.str[4]!=0xd55c ||
            value.guard!=300 || LoadStringW(map,103,wide,6)!=5 || wide[4]!=0xd55c || wide[5] ||
            LoadStringA(map,103,narrow,5)!=4 || narrow[0]!='T' || narrow[3]!='t' || narrow[4])
            ExitProcess(60);
        if (!FreeLibrary(map)) ExitProcess(61);
    }
}

static void check_icon(HMODULE self)
{
    WCHAR path[MAX_PATH];
    HMODULE shell=LoadLibraryW(L"shell32.dll");
    UINT (WINAPI *extract)(LPCWSTR,int,HICON *,HICON *,UINT)=(void *)GetProcAddress(shell,"ExtractIconExW");
    if (!extract || !GetModuleFileNameW(self,path,MAX_PATH)) ExitProcess(55);
    HMODULE image=LoadLibraryExW(path,NULL,LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (image!=self || !FreeLibrary(image) || extract(path,-1,NULL,NULL,0)!=1) ExitProcess(56);
    HICON icon=NULL;
    if (extract(path,0,NULL,&icon,1)!=1 || !icon || !DestroyIcon(icon)) ExitProcess(57);
    HICON (WINAPI *associated)(HMODULE,LPWSTR,WORD *)=(void *)GetProcAddress(shell,"ExtractAssociatedIconW");
    HICON (WINAPI *associated_a)(HMODULE,LPSTR,WORD *)=(void *)GetProcAddress(shell,"ExtractAssociatedIconA");
    WORD index=0;
    char ansi[MAX_PATH];
    for (unsigned i=0; i<MAX_PATH; ++i) if (!(ansi[i]=(char)path[i])) break;
    if (!associated_a || !(icon=associated_a(self,ansi,NULL)) || !DestroyIcon(icon)) ExitProcess(59);
    if (!associated || !(icon=associated(self,path,&index)) || index) ExitProcess(60);
    FreeLibrary(shell);
    HICON copy=CopyImage(icon,IMAGE_ICON,16,16,0);
    ICONINFO planes;
    if (!copy || copy==icon || !DestroyIcon(icon) || !GetIconInfo(copy,&planes) ||
        !planes.fIcon || planes.xHotspot!=8 || planes.yHotspot!=8 ||
        !DeleteObject(planes.hbmColor) || !DeleteObject(planes.hbmMask) || !DestroyIcon(copy))
        ExitProcess(58);
}

static LPARAM moved,sized;
static UINT activation;
static unsigned themes;
static LRESULT CALLBACK position_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_MOUSEACTIVATE && hwnd==(HWND)wp) return MA_NOACTIVATE;
    if (msg==WM_THEMECHANGED) ++themes;
    if (msg==WM_ACTIVATEAPP && wp) activation=activation*10+1;
    if (msg==WM_NCACTIVATE && wp) activation=activation*10+2;
    if (msg==WM_ACTIVATE && LOWORD(wp)==WA_ACTIVE) activation=activation*10+3;
    if (msg==WM_SETFOCUS) activation=activation*10+4;
    if (msg==WM_SIZE) sized=lp;
    if (msg==WM_MOVE) moved=lp;
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static unsigned lifecycle;
static LRESULT CALLBACK startup_proc(HWND,UINT,WPARAM,LPARAM);
static LRESULT CALLBACK live_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_CREATE) lifecycle=lifecycle*10+2;
    if (msg==WM_DESTROY) {
        lifecycle=lifecycle*10+3;
        SetWindowLongW(hwnd,GWL_WNDPROC,(LONG)startup_proc);
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
static LRESULT CALLBACK startup_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_NCCREATE) {
        lifecycle=lifecycle*10+1;
        SetWindowLongW(hwnd,GWL_WNDPROC,(LONG)live_proc);
    }
    if (msg==WM_NCDESTROY) lifecycle=lifecycle*10+4;
    return DefWindowProcW(hwnd,msg,wp,lp);
}
static void check_subclass_lifetime(HMODULE self)
{
    WNDCLASSW wc={.lpfnWndProc=startup_proc,.hInstance=self,.lpszClassName=L"GuestLifetime"};
    if (!RegisterClassW(&wc)) ExitProcess(71);
    HWND h=CreateWindowExW(0,wc.lpszClassName,L"",WS_POPUP,0,0,1,1,HWND_MESSAGE,NULL,self,NULL);
    if (!h || lifecycle!=12 || !DestroyWindow(h) || lifecycle!=1234) ExitProcess(72);
}

static WNDPROC previous;
static LRESULT CALLBACK subclass(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_APP+9) return GetWindowLongW(hwnd,GWL_USERDATA);
    if (msg==WM_APP+10 && wp==0x80000002u && lp==-9) return GetCurrentThreadId();
    return CallWindowProcW(previous,hwnd,msg,wp,lp);
}

static LRESULT (WINAPI *timed_send)(HWND,UINT,WPARAM,LPARAM,UINT,UINT,PDWORD_PTR);
static DWORD WINAPI send_from_thread(void *target)
{
    DWORD_PTR result=0;
    if (!timed_send(target,WM_APP+10,0x80000002u,-9,SMTO_NORMAL,3000,&result)) return 1;
    return result!=GetWindowThreadProcessId(target,NULL);
}

static UINT_PTR fired;
static void CALLBACK timer_proc(HWND hwnd,UINT msg,UINT_PTR id,DWORD time)
{
    if (hwnd || msg!=WM_TIMER) ExitProcess(19);
    fired=id;
}

static void check_clipboard(HWND owner)
{
    if (OleInitialize(NULL)!=S_OK) ExitProcess(48);
    HGLOBAL mem=GlobalAlloc(GMEM_MOVEABLE,16);
    WCHAR *text=GlobalLock(mem);
    if (!text) ExitProcess(49);
    text[0]=0xd55c;
    text[1]=0;
    GlobalUnlock(mem);
    UINT registered=RegisterClipboardFormatW(L"Test.Format"),formats[]={CF_DIB,CF_UNICODETEXT};
    WCHAR wide[16];
    char ansi[16];
    if (!registered || GetClipboardFormatNameW(registered,wide,16)!=11 ||
        GetClipboardFormatNameA(registered,ansi,16)!=11 ||
        wide[0]!='T' || wide[10]!='t' || wide[11] || ansi[0]!='T' || ansi[10]!='t' || ansi[11])
        ExitProcess(451);
    if (!OpenClipboard(owner) || !EmptyClipboard() || GetOpenClipboardWindow()!=owner ||
        GetClipboardOwner()!=owner || GetClipboardViewer() || CountClipboardFormats() ||
        GetPriorityClipboardFormat(formats,2)) ExitProcess(452);
    DWORD sequence=GetClipboardSequenceNumber();
    if (SetClipboardData(CF_UNICODETEXT,mem)!=mem ||
        !IsClipboardFormatAvailable(CF_UNICODETEXT) || !CloseClipboard()) ExitProcess(50);
    if (GetOpenClipboardWindow() || GetClipboardOwner()!=owner || CountClipboardFormats()!=1 ||
        GetPriorityClipboardFormat(formats,2)!=CF_UNICODETEXT || GetPriorityClipboardFormat(formats,1)!=-1 ||
        GetClipboardSequenceNumber()==sequence) ExitProcess(453);
    IDataObject *data=NULL;
    if (OleGetClipboard(&data)!=S_OK || !data) ExitProcess(51);
    FORMATETC format={CF_UNICODETEXT,NULL,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    STGMEDIUM result;
    if (data->lpVtbl->GetData(data,&format,&result)!=S_OK || result.tymed!=TYMED_HGLOBAL ||
        !(text=GlobalLock(result.hGlobal)) || text[0]!=0xd55c || text[1]) ExitProcess(52);
    GlobalUnlock(result.hGlobal);
    GlobalFree(result.hGlobal);
    data->lpVtbl->Release(data);
    if (!OpenClipboard(owner) || !EmptyClipboard() || !CloseClipboard()) ExitProcess(53);
    OleUninitialize();
}

static unsigned observed;
static LRESULT CALLBACK check_message(int code,WPARAM w,LPARAM l)
{
    const MSG *msg=(const MSG *)l;
    if (code==HC_ACTION && w==PM_REMOVE && msg->message==WM_APP+7) observed++;
    return CallNextHookEx(NULL,code,w,l);
}
static void check_raw_devices(void)
{
    struct { RAWINPUTDEVICELIST list[2]; UINT guard; } devices;
    UINT count=0;
    devices.guard=234;
    if (GetRawInputDeviceList(NULL,&count,sizeof(RAWINPUTDEVICELIST)) || count!=2 ||
        GetRawInputDeviceList(devices.list,&count,sizeof(RAWINPUTDEVICELIST))!=2 ||
        devices.guard!=234 || devices.list[0].dwType!=RIM_TYPEMOUSE ||
        devices.list[1].dwType!=RIM_TYPEKEYBOARD) ExitProcess(40);
    RID_DEVICE_INFO info;
    UINT size=info.cbSize=sizeof(info);
    if (GetRawInputDeviceInfoW(devices.list[1].hDevice,RIDI_DEVICEINFO,&info,&size)!=sizeof(info) ||
        info.dwType!=RIM_TYPEKEYBOARD) ExitProcess(41);
    RAWINPUTDEVICE keyboard={1,6,0,NULL},registered;
    count=1;
    if (!RegisterRawInputDevices(&keyboard,1,sizeof(keyboard)) ||
        GetRegisteredRawInputDevices(&registered,&count,sizeof(registered))!=1 ||
        registered.usUsage!=6 || registered.hwndTarget) ExitProcess(43);
    keyboard.dwFlags=RIDEV_REMOVE;
    if (!RegisterRawInputDevices(&keyboard,1,sizeof(keyboard)) ||
        GetRegisteredRawInputDevices(NULL,&count,sizeof(registered)) || count) ExitProcess(44);
}
static void check_queue(void)
{
    check_raw_devices();
    HHOOK hook=SetWindowsHookExW(WH_GETMESSAGE,check_message,NULL,GetCurrentThreadId());
    HHOOK ansi=SetWindowsHookExA(WH_GETMESSAGE,check_message,NULL,GetCurrentThreadId());
    if (!hook || !ansi) ExitProcess(45);
    MSG msg;
    HWND thread=(HWND)(INT_PTR)-1;
    if (PeekMessageA(&msg,NULL,0,0,PM_NOREMOVE) ||
        !PostThreadMessageW(GetCurrentThreadId(),WM_APP+7,15,-11)) ExitProcess(20);
    if (SetMessageExtraInfo(0x12345678) || GetMessageExtraInfo()!=0x12345678 ||
        MsgWaitForMultipleObjectsEx(0,NULL,0,QS_POSTMESSAGE,MWMO_INPUTAVAILABLE)!=WAIT_OBJECT_0)
        ExitProcess(36);
    UINT_PTR id=SetTimer(NULL,0,10,timer_proc);
    if (!id || GetMessageA(&msg,NULL,WM_TIMER,WM_TIMER)!=TRUE || msg.hwnd ||
        msg.message!=WM_TIMER || msg.wParam!=id || msg.lParam!=(LPARAM)timer_proc ||
        !KillTimer(NULL,id)) ExitProcess(21);
    if ((DWORD)GetMessageTime()!=msg.time || GetMessageExtraInfo() ||
        GetMessagePos()!=MAKELONG(msg.pt.x,msg.pt.y)) ExitProcess(37);
    DispatchMessageW(&msg);
    if (fired!=id || GetMessageW(&msg,thread,0,0)!=TRUE || msg.message!=WM_APP+7 ||
        msg.wParam!=15 || msg.lParam!=-11) ExitProcess(22);
    if (observed!=2 || !UnhookWindowsHookEx(ansi) || !UnhookWindowsHookEx(hook) ||
        UnhookWindowsHookEx(hook)) ExitProcess(46);
    fired=0;
    id=SetTimer(NULL,0,10,timer_proc);
    if (!id || GetMessageA(&msg,NULL,0,0)!=TRUE || msg.message!=WM_TIMER || !KillTimer(NULL,id))
        ExitProcess(23);
    DispatchMessageA(&msg);
    if (fired!=id || GetMessageA(&msg,(HWND)0x12345678,0,0)!=-1 ||
        GetLastError()!=ERROR_INVALID_WINDOW_HANDLE) ExitProcess(25);
}

static HWINEVENTHOOK event_hook;
static HWND event_target;
static void CALLBACK win_event(HWINEVENTHOOK hook,DWORD event,HWND hwnd,LONG object,LONG child,
                               DWORD thread,DWORD time)
{
    if (hook!=event_hook || event!=EVENT_OBJECT_NAMECHANGE || thread!=GetCurrentThreadId() ||
        object!=OBJID_CLIENT || child!=9 || event_target) ExitProcess(62);
    event_target=hwnd;
}

static BOOL CALLBACK find_self(HWND hwnd,LPARAM data)
{
    if (hwnd!=*(HWND *)data) return TRUE;
    *(HWND *)data=NULL;
    return FALSE;
}
static DWORD WINAPI render_thread(void *arg)
{
    HWND hwnd=arg;
    HDC dc=GetDC(hwnd);
    POINT origin;
    if (!dc || WindowFromDC(dc)!=hwnd || !GetWindowOrgEx(dc,&origin) || origin.x || origin.y ||
        !SetWindowOrgEx(dc,8,9,NULL) || !ReleaseDC(hwnd,dc) || ReleaseDC(hwnd,dc)) return 1;
    return 0;
}

static DWORD WINAPI layered_thread(void *arg)
{
    HWND hwnd=arg;
    HDC dc=CreateCompatibleDC(NULL);
    static BITMAPINFO image={.bmiHeader={
        .biSize=sizeof(BITMAPINFOHEADER),.biWidth=3,.biHeight=2,.biPlanes=1,.biBitCount=32}};
    DWORD *data=NULL;
    HBITMAP bitmap=CreateDIBSection(dc,&image,DIB_RGB_COLORS,(void **)&data,NULL,0);
    HGDIOBJ old=SelectObject(dc,bitmap);
    if (!dc || !bitmap || !old || !data) return 101;
    struct { DIBSECTION dib; DWORD guard; } object={.guard=0x76543210};
    if (GetCurrentObject(dc,OBJ_BITMAP)!=bitmap || GetObjectType(bitmap)!=OBJ_BITMAP ||
        GetObjectW(bitmap,0,NULL)!=sizeof(BITMAP) ||
        GetObjectA(bitmap,sizeof(BITMAP),&object.dib)!=sizeof(BITMAP) ||
        object.dib.dsBm.bmBits!=data || object.dib.dsBmih.biSize ||
        GetObjectW(bitmap,sizeof(object.dib),&object.dib)!=sizeof(object.dib) ||
        object.dib.dsBm.bmWidth!=3 || object.dib.dsBm.bmWidthBytes!=12 || object.dib.dsBm.bmBits!=data ||
        object.dib.dsBmih.biHeight!=2 || object.guard!=0x76543210) return 107;
    /* Bottom-up DIB, skip the first column. */
    data[4]=0x80402010; data[5]=0xff0000ff;
    data[1]=0xff302010; data[2]=0xffaabbcc;
    POINT src={1,0};
    SIZE size={2,2};
    BLENDFUNCTION blend={AC_SRC_OVER,0,128,AC_SRC_ALPHA};
    if (!UpdateLayeredWindow(hwnd,NULL,NULL,&size,dc,&src,0,&blend,ULW_ALPHA)) return 102;
    RECT dirty={1,0,2,1};
    UPDATELAYEREDWINDOWINFO info={sizeof(info),NULL,NULL,&size,dc,&src,RGB(0,0,255),NULL,
                                  ULW_COLORKEY|ULW_EX_NORESIZE,&dirty};
    data[4]=0x11111111;
    if (!UpdateLayeredWindowIndirect(hwnd,&info)) return 103;
    HDC window=GetDC(hwnd);
    DWORD *(__cdecl *display_bits)(HDC)=(void *)required(GetModuleHandleW(L"gdi32.dll"),"DisplayBits");
    DWORD *pixels=display_bits(window);
    if (!pixels || pixels[0]!=0x40204080 || pixels[1]!=0 || pixels[2]!=0x80102030 ||
        pixels[3]!=0x80ccbbaa || GetPixel(window,0,0)!=RGB(128,64,32) || !ReleaseDC(hwnd,window)) return 104;
    size.cx=3;
    if (UpdateLayeredWindowIndirect(hwnd,&info) || GetLastError()!=ERROR_INCORRECT_SIZE) return 105;
    size.cx=2;
    src.x=2;
    if (UpdateLayeredWindowIndirect(hwnd,&info) || GetLastError()!=ERROR_INVALID_PARAMETER) return 106;
    return SelectObject(dc,old)==bitmap && DeleteObject(bitmap) && DeleteDC(dc) ? 0 : 107;
}

static void check_layered(HMODULE self)
{
    WNDCLASSW wc={.lpfnWndProc=DefWindowProcW,.hInstance=self,.lpszClassName=L"LayeredDisplay"};
    if (!RegisterClassW(&wc)) ExitProcess(100);
    HWND hwnd=CreateWindowExW(WS_EX_LAYERED,wc.lpszClassName,L"",WS_POPUP,0,0,2,2,NULL,NULL,self,NULL);
    HANDLE renderer=CreateThread(NULL,0,layered_thread,hwnd,0,NULL);
    DWORD result=0;
    if (!hwnd || !renderer || WaitForSingleObject(renderer,5000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(renderer,&result) || !CloseHandle(renderer)) ExitProcess(108);
    if (result) ExitProcess(result);
    BOOL (WINAPI *get_layered)(HWND,COLORREF *,BYTE *,DWORD *)=
        (void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetLayeredWindowAttributes");
    BYTE alpha=1;
    COLORREF key=~0u;
    DWORD flags=0;
    if (!get_layered || get_layered(hwnd,&key,&alpha,&flags) ||
        GetLastError()!=ERROR_INVALID_WINDOW_HANDLE || alpha!=1) ExitProcess(187);
    if (!SetLayeredWindowAttributes(hwnd,0,128,LWA_ALPHA) ||
        !get_layered(hwnd,&key,&alpha,&flags) || alpha!=128 || flags!=LWA_ALPHA ||
        !get_layered(hwnd,NULL,NULL,NULL) ||
        UpdateLayeredWindow(hwnd,NULL,NULL,NULL,NULL,NULL,0,NULL,0) ||
        GetLastError()!=ERROR_INVALID_PARAMETER || !DestroyWindow(hwnd)) ExitProcess(109);
}

static void check_layout(HWND hwnd)
{
    HDC dc=GetDC(hwnd);
    HRGN r=CreateRectRgn(0,0,0,0);
    RECT client,screen;
    POINT origin={0},point={4,8},dc_origin;
    if (!dc || !r || !GetClientRect(hwnd,&client) || !ClientToScreen(hwnd,&origin) ||
        !GetDCOrgEx(dc,&dc_origin) || dc_origin.x!=origin.x || dc_origin.y!=origin.y ||
        GetRandomRgn(dc,r,1)!=0 || GetRandomRgn(dc,r,SYSRGN)!=1 || GetRgnBox(r,&screen)!=SIMPLEREGION ||
        screen.left!=origin.x || screen.top!=origin.y ||
        screen.right!=origin.x+client.right || screen.bottom!=origin.y+client.bottom) ExitProcess(90);
    if (SetLayout(dc,LAYOUT_RTL)!=0 || GetLayout(dc)!=LAYOUT_RTL || GetMapMode(dc)!=MM_ANISOTROPIC ||
        !LPtoDP(dc,&point,1) || point.x!=client.right-5 || point.y!=8 ||
        !DPtoLP(dc,&point,1) || point.x!=4 || point.y!=8 || SetLayout(dc,0)!=LAYOUT_RTL)
        ExitProcess(91);
    if (!DeleteObject(r) || !ReleaseDC(hwnd,dc)) ExitProcess(92);
    HDC metrics=CreateICW(L"DISPLAY",NULL,NULL,NULL);
    if (!metrics || GetDeviceCaps(metrics,BITSPIXEL)!=32 || GetDeviceCaps(metrics,HORZRES)<=0 ||
        !DeleteDC(metrics)) ExitProcess(93);
}

static void check_renderer(HWND h)
{
    DWORD before=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
    HDC own=GetDC(h);
    if (!before || !GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS) || !own ||
        GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)<=before ||
        !SetWindowOrgEx(own,2,4,NULL)) ExitProcess(75);
    DWORD code;
    POINT origin;
    HANDLE thread=CreateThread(NULL,0,render_thread,h,0,NULL);
    if (!thread || WaitForSingleObject(thread,5000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(thread,&code) || code || !CloseHandle(thread)) ExitProcess(76);
    if (!GetWindowOrgEx(own,&origin) || origin.x!=2 || origin.y!=4 || !ReleaseDC(h,own) ||
        GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)!=before) ExitProcess(77);
}

static void check_composition(HWND h)
{
    HMODULE dwm=LoadLibraryW(L"dwmapi.dll");
    HRESULT (WINAPI *composition)(BOOL *)=(void *)required(dwm,"DwmIsCompositionEnabled");
    HRESULT (WINAPI *colorization)(DWORD *,BOOL *)=(void *)required(dwm,"DwmGetColorizationColor");
    HRESULT (WINAPI *attribute)(HWND,DWORD,void *,DWORD)=(void *)required(dwm,"DwmGetWindowAttribute");
    RECT bounds={0};
    BOOL enabled=FALSE, opaque=FALSE;
    DWORD color=0;
    if (composition(NULL)!=E_INVALIDARG || composition(&enabled)!=S_OK || !enabled ||
        colorization(&color,&opaque)!=S_OK || color!=0xc40078d7 || opaque ||
        attribute(h,9,&bounds,sizeof(bounds)-1)!=HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) ||
        attribute(h,9,&bounds,sizeof(bounds))!=S_OK ||
        bounds.left!=18 || bounds.top!=21 || bounds.right!=248 || bounds.bottom!=211 ||
        !FreeLibrary(dwm)) ExitProcess(85);
}

static LRESULT CALLBACK replacement_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_APP+57) return 4321;
    return DefWindowProcW(hwnd,msg,wp,lp);
}
static void check_class_changes(HMODULE self,HWND window,LPCWSTR name)
{
    HMODULE user=GetModuleHandleW(L"user32.dll");
    DWORD (WINAPI *set_w)(HWND,INT,LONG)=(void *)GetProcAddress(user,"SetClassLongW");
    DWORD (WINAPI *set_a)(HWND,INT,LONG)=(void *)GetProcAddress(user,"SetClassLongA");
    WNDCLASSEXW current={.cbSize=sizeof(current)};
    if (!set_w || !set_a || set_w(window,GCL_STYLE,CS_DBLCLKS) ||
        GetClassLongA(window,GCL_STYLE)!=CS_DBLCLKS || set_a(window,GCL_STYLE,0)!=CS_DBLCLKS ||
        set_w(window,GCL_HCURSOR,32513) || GetClassLongW(window,GCL_HCURSOR)!=32513 ||
        set_w(window,GCL_HCURSOR,0)!=32513) ExitProcess(194);
    char menu[]="aMenu";
    if (set_a(window,GCL_MENUNAME,(LONG)menu)) ExitProcess(195);
    menu[0]='?';
    LPCWSTR wide=(LPCWSTR)GetClassLongW(window,GCL_MENUNAME);
    LPCSTR ansi=(LPCSTR)GetClassLongA(window,GCL_MENUNAME);
    if (!wide || !ansi || wide[0]!='a' || ansi[0]!='a' || wide[4]!='u' || ansi[5] ||
        set_w(window,GCL_MENUNAME,35)!=(DWORD)wide || set_a(window,GCL_MENUNAME,0)!=35) ExitProcess(196);
    if (set_w(window,GCL_WNDPROC,1) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        set_w(window,GCL_WNDPROC,(LONG)replacement_proc)!=(DWORD)position_proc ||
        !GetClassInfoExW(self,name,&current) || current.lpfnWndProc!=replacement_proc ||
        GetWindowLongW(window,GWL_WNDPROC)!=(LONG)position_proc) ExitProcess(197);
    HWND next=CreateWindowExW(0,name,L"Message sink",0,0,0,1,1,HWND_MESSAGE,NULL,self,NULL);
    HWND query=next,root=GetAncestor(next,GA_PARENT);
    if (!next || !root || root==GetDesktopWindow() || !IsWindow(root) || GetAncestor(next,GA_ROOT)!=next ||
        !EnumThreadWindows(GetCurrentThreadId(),find_self,(LPARAM)&query) ||
        !EnumWindows(find_self,(LPARAM)&query) || query!=next || IsWindowVisible(next) ||
        SendMessageW(next,WM_APP+57,0,0)!=4321) ExitProcess(463);
    if (FindWindowExW(HWND_MESSAGE,NULL,name,L"Message sink")!=next ||
        FindWindowExW(NULL,NULL,name,L"Message sink")!=next ||
        FindWindowExW(GetDesktopWindow(),NULL,name,L"Message sink") ||
        FindWindowExW(HWND_MESSAGE,next,name,L"Message sink")) ExitProcess(464);
    if (!next || GetWindowLongW(next,GWL_WNDPROC)!=(LONG)replacement_proc ||
        set_w(window,GCL_WNDPROC,(LONG)position_proc)!=(DWORD)replacement_proc ||
        GetWindowLongW(next,GWL_WNDPROC)!=(LONG)replacement_proc ||
        GetClassLongW(next,GCL_WNDPROC)!=(DWORD)position_proc || !DestroyWindow(next)) ExitProcess(198);
}
static void check_position(HMODULE self)
{
    WNDCLASSW wc={.lpfnWndProc=position_proc,.hInstance=self,.lpszClassName=L"GuestPlacement"};
    ATOM atom=RegisterClassW(&wc);
    if (!atom) ExitProcess(11);
    HWND h=CreateWindowExW(0,wc.lpszClassName,L"",WS_OVERLAPPEDWINDOW,18,21,230,190,NULL,NULL,self,NULL);
    RECT r;
    POINT origin={0};
    if (!h || !GetWindowRect(h,&r) || r.left!=18 || r.top!=21 || r.right!=248 || r.bottom!=211)
        ExitProcess(12);
    if (GetCapture() || SetCapture(h) || GetCapture()!=h || !ReleaseCapture() || GetCapture())
        ExitProcess(78);
    HKL layouts[2]={NULL,(HKL)42};
    WCHAR klid[KL_NAMELENGTH];
    if (GetKeyboardLayoutList(0,NULL)!=1 || GetKeyboardLayoutList(2,layouts)!=1 ||
        !layouts[0] || layouts[0]!=GetKeyboardLayout(0) || layouts[1]!=(HKL)42 ||
        GetKeyboardLayoutList(-1,layouts) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        ActivateKeyboardLayout(layouts[0],KLF_ACTIVATE)!=layouts[0] ||
        !GetKeyboardLayoutNameW(klid) || lstrlenW(klid)!=KL_NAMELENGTH-1) ExitProcess(82);
    POINT a={5,9},b=a;
    MapWindowPoints(h,NULL,&a,1);
    if (!ClientToScreen(h,&b) || a.x!=b.x || a.y!=b.y) ExitProcess(83);
    MapWindowPoints(NULL,h,&a,1);
    if (a.x!=5 || a.y!=9) ExitProcess(84);
    check_composition(h);
    check_renderer(h);
    check_layout(h);
    HWND query=h;
    WNDCLASSEXW reg={.cbSize=sizeof(reg)};
    char text[8];
    if (!EnumThreadWindows(GetCurrentThreadId()+1,find_self,(LPARAM)&query) || query!=h ||
        EnumThreadWindows(GetCurrentThreadId(),find_self,(LPARAM)&query) || query) ExitProcess(86);
    query=h;
    if (EnumWindows(find_self,(LPARAM)&query) || query ||
        GetClassInfoExW(self,wc.lpszClassName,&reg)!=atom || reg.lpfnWndProc!=position_proc)
        ExitProcess(66);
    HMODULE user=GetModuleHandleW(L"user32.dll");
    BOOL (WINAPI *lookupW)(HINSTANCE,LPCWSTR,WNDCLASSW *)=(void *)GetProcAddress(user,"GetClassInfoW");
    BOOL (WINAPI *lookupA)(HINSTANCE,LPCSTR,WNDCLASSA *)=(void *)GetProcAddress(user,"GetClassInfoA");
    WNDCLASSW retrieved;
    WNDCLASSA narrow_class;
    if (!lookupW || !lookupA || lookupW(self,MAKEINTRESOURCEW(atom),&retrieved)!=atom ||
        retrieved.lpfnWndProc!=position_proc || retrieved.lpszClassName!=MAKEINTRESOURCEW(atom) ||
        lookupA(self,"guestplacement",&narrow_class)!=atom || narrow_class.hInstance!=self ||
        narrow_class.lpfnWndProc!=position_proc || narrow_class.lpszClassName[0]!='g') ExitProcess(178);
    check_class_changes(self,h,wc.lpszClassName);
    if (!SetWindowTextW(h,L"Test") || GetWindowTextLengthW(h)!=4 ||
        GetWindowTextA(h,text,sizeof(text))!=4 || text[0]!='T' || text[3]!='t' || text[4])
        ExitProcess(67);
    if (FindWindowW(MAKEINTRESOURCEW(atom),L"test")!=h ||
        FindWindowExA(NULL,NULL,"guestplacement","TEST")!=h ||
        FindWindowExA(NULL,h,"GuestPlacement",NULL) || FindWindowW(wc.lpszClassName,L"Te"))
        ExitProcess(68);
    event_hook=SetWinEventHook(EVENT_OBJECT_NAMECHANGE,EVENT_OBJECT_NAMECHANGE,NULL,win_event,
                              GetCurrentProcessId(),GetCurrentThreadId(),WINEVENT_OUTOFCONTEXT);
    if (!event_hook) ExitProcess(63);
    NotifyWinEvent(EVENT_OBJECT_NAMECHANGE,h,OBJID_CLIENT,9);
    if (event_target) ExitProcess(64);
    MSG event_msg;
    PeekMessageW(&event_msg,NULL,WM_APP+11,WM_APP+11,PM_NOREMOVE);
    if (event_target!=h || !UnhookWinEvent(event_hook) || UnhookWinEvent(event_hook)) ExitProcess(65);
    HMODULE theme=LoadLibraryW(L"uxtheme.dll");
    HRESULT (WINAPI *set_theme)(HWND,LPCWSTR,LPCWSTR)=(void *)GetProcAddress(theme,"SetWindowTheme");
    if (!theme || !set_theme || set_theme(NULL,NULL,NULL)!=E_HANDLE ||
        set_theme(h,L"CustomTheme",L"ListView")!=S_OK || themes!=1 ||
        (ULONG_PTR)GetPropW(h,L"ux_subapp")!=FindAtomW(L"CustomTheme") || !FindAtomW(L"ListView") ||
        set_theme(h,NULL,NULL)!=S_OK || themes!=2 || GetPropW(h,L"ux_subapp") ||
        FindAtomW(L"CustomTheme") || !FreeLibrary(theme)) ExitProcess(81);
    char name[32];
    WCHAR wide[32];
    DWORD pid=0;
    if (GetWindowThreadProcessId(h,&pid)!=GetCurrentThreadId() || pid!=GetCurrentProcessId() ||
        GetClassLongA(h,GCW_ATOM)!=atom || GetClassLongW(h,GCL_WNDPROC)!=(ULONG_PTR)position_proc ||
        GetClassNameA(h,name,sizeof(name))!=14 || name[13]!='t' || name[14] ||
        GetClassNameW(h,wide,6)!=5 || wide[4]!='t' || wide[5] ||
        GetWindowLongA(h,GWL_WNDPROC)!=(LONG)position_proc || IsWindowVisible(h)) ExitProcess(31);
    SetLastError(0);
    if (SetWindowLongA(h,GWL_USERDATA,(LONG)0xfedcba98) || GetLastError() ||
        GetWindowLongA(h,GWL_USERDATA)!=(LONG)0xfedcba98) ExitProcess(33);
    previous=(WNDPROC)SetWindowLongW(h,GWL_WNDPROC,(LONG)subclass);
    if (previous!=position_proc || GetWindowLongW(h,GWL_WNDPROC)!=(LONG)subclass ||
        GetClassLongW(h,GCL_WNDPROC)!=(DWORD)position_proc ||
        SendMessageW(h,WM_APP+9,0,0)!=(LONG)0xfedcba98) ExitProcess(34);
    timed_send=(void *)GetProcAddress(user,"SendMessageTimeoutW");
    DWORD_PTR reply=0;
    if (!timed_send || !timed_send(h,WM_APP+9,0,0,SMTO_BLOCK,0,&reply) ||
        reply!=0xfedcba98u || timed_send(h,WM_APP+9,0,0,0x8000,1,NULL) ||
        GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(181);
    HANDLE sender=CreateThread(NULL,0,send_from_thread,h,0,NULL);
    if (!sender) ExitProcess(182);
    DWORD result;
    for (int count=0;count<500 && WaitForSingleObject(sender,10)==WAIT_TIMEOUT;count++)
        PeekMessageW(&event_msg,NULL,WM_APP+11,WM_APP+11,PM_NOREMOVE);
    if (!GetExitCodeThread(sender,&result) || result || !CloseHandle(sender)) ExitProcess(183);
    if (SetWindowLongW(h,GWL_WNDPROC,1) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        SetWindowLongW(h,GWL_WNDPROC,(LONG)previous)!=(LONG)subclass ||
        SetWindowLongW(h,GWL_USERDATA,0)!=(LONG)0xfedcba98) ExitProcess(35);
    UINT flags=SWP_NOACTIVATE|SWP_NOZORDER|SWP_FRAMECHANGED;
    SetWindowLongW(h,GWL_STYLE,WS_POPUP);
    if (!SetWindowPos(h,NULL,-7,6,301,205,flags) ||
        !GetWindowRect(h,&r) || r.left!=-7 || r.top!=6 || r.right!=294 || r.bottom!=211 ||
        !GetClientRect(h,&r) || r.right!=301 || r.bottom!=205 ||
        !ClientToScreen(h,&origin) || origin.x!=-7 || origin.y!=6 ||
        moved!=MAKELPARAM(-7,6) || sized!=MAKELPARAM(301,205)) ExitProcess(13);
    SetWindowLongW(h,GWL_STYLE,WS_OVERLAPPEDWINDOW);
    if (!SetWindowPos(h,NULL,18,21,230,190,flags) ||
        !GetClientRect(h,&r) || r.right!=214 || r.bottom!=151 ||
        moved!=MAKELPARAM(26,52) || sized!=MAKELPARAM(214,151)) ExitProcess(14);
    MSG msg;
    HWND thread=(HWND)(INT_PTR)-1;
    if (!PostThreadMessageA(GetCurrentThreadId(),WM_APP+3,0x81234567u,-37) ||
        !PostMessageW(h,WM_APP+4,5,-7) ||
        !PeekMessageW(&msg,h,WM_APP+4,WM_APP+4,PM_REMOVE) ||
        msg.hwnd!=h || msg.wParam!=5 || msg.lParam!=-7 ||
        !PeekMessageA(&msg,thread,0,0,PM_NOREMOVE) || msg.hwnd || msg.message!=WM_APP+3 ||
        !PeekMessageW(&msg,thread,0,0,PM_REMOVE) || msg.wParam!=0x81234567u || msg.lParam!=-37 ||
        PeekMessageW(&msg,thread,0,0,PM_REMOVE)) ExitProcess(17);
    if (!PostThreadMessageW(GetCurrentThreadId(),WM_CHAR,'a',17) ||
        !PeekMessageA(&msg,thread,WM_CHAR,WM_CHAR,PM_REMOVE) || msg.wParam!='a' || msg.lParam!=17 ||
        !PostMessageA(h,WM_CHAR,'b',19) ||
        !PeekMessageW(&msg,h,WM_CHAR,WM_CHAR,PM_REMOVE) || msg.wParam!='b' || msg.lParam!=19 ||
        PostThreadMessageA(GetCurrentThreadId(),WM_SETTEXT,0,(LPARAM)"unsafe") ||
        GetLastError()!=ERROR_MESSAGE_SYNC_ONLY ||
        PostThreadMessageW(~0u,WM_APP,0,0) || GetLastError()!=ERROR_INVALID_THREAD_ID) ExitProcess(18);
    /* A synthetic key message has no browser text to consume. A Unicode
     * IME result does, and DefWindowProc must queue it exactly once. */
    msg=(MSG){.hwnd=h,.message=WM_KEYDOWN,.wParam='1',.lParam=1};
    if (GetInputState() || !TranslateMessage(&msg) || PeekMessageW(&msg,h,WM_CHAR,WM_CHAR,PM_REMOVE)) ExitProcess(181);
    if (DefWindowProcW(h,WM_IME_CHAR,0xd55c,1) ||
        !PeekMessageW(&msg,h,WM_CHAR,WM_CHAR,PM_REMOVE) || msg.wParam!=0xd55c || msg.lParam!=1 ||
        PeekMessageW(&msg,h,WM_CHAR,WM_CHAR,PM_REMOVE)) ExitProcess(182);
    if (UnregisterClassW(wc.lpszClassName,(HINSTANCE)1) || GetLastError()!=ERROR_CLASS_DOES_NOT_EXIST ||
        UnregisterClassA("guestplacement",self) || GetLastError()!=ERROR_CLASS_HAS_WINDOWS)
        ExitProcess(26);
    if (GetForegroundWindow()==h) ExitProcess(16);
    ShowWindow(h,SW_SHOW);
    if (!IsWindowVisible(h)) ExitProcess(32);
    if (GetTopWindow(NULL)!=h) ExitProcess(33);
    BOOL (WINAPI *track)(TRACKMOUSEEVENT *)=(void *)GetProcAddress(user,"TrackMouseEvent");
    BOOL (WINAPI *clip)(const RECT *)=(void *)GetProcAddress(user,"ClipCursor");
    BOOL (WINAPI *read_clip)(RECT *)=(void *)GetProcAddress(user,"GetClipCursor");
    BOOL (WINAPI *move_cursor)(int,int)=(void *)GetProcAddress(user,"SetCursorPos");
    TRACKMOUSEEVENT tracking={sizeof(tracking),TME_LEAVE,h,HOVER_DEFAULT};
    if (!track || !track(&tracking)) ExitProcess(189);
    tracking.dwFlags=TME_LEAVE|TME_CANCEL;
    if (!track(&tracking)) ExitProcess(190);
    tracking.dwFlags=TME_QUERY;
    if (!track(&tracking) || tracking.dwFlags || tracking.hwndTrack) ExitProcess(191);
    RECT bounds={11,15,100,145};
    if (!clip || !read_clip || !move_cursor || !clip(&bounds) || !move_cursor(140,10) ||
        !read_clip(&r) || r.left!=11 || r.bottom!=145 || !clip(NULL)) ExitProcess(192);
    if (GetTopWindow(h)) ExitProcess(34);
    HMENU (WINAPI *system_menu)(HWND,BOOL)=(void *)GetProcAddress(user,"GetSystemMenu");
    int (WINAPI *menu_count)(HMENU)=(void *)GetProcAddress(user,"GetMenuItemCount");
    BOOL (WINAPI *remove_item)(HMENU,UINT,UINT)=(void *)GetProcAddress(user,"RemoveMenu");
    UINT (WINAPI *item_id)(HMENU,int)=(void *)GetProcAddress(user,"GetMenuItemID");
    HMENU menu=system_menu ? system_menu(h,FALSE) : NULL;
    if (!menu || !menu_count || !remove_item || system_menu(h,FALSE)!=menu ||
        menu_count(menu)!=7 || !item_id || item_id(menu,6)!=SC_CLOSE ||
        !remove_item(menu,SC_CLOSE,MF_BYCOMMAND) || menu_count(menu)!=6 ||
        system_menu(h,TRUE) || menu_count(system_menu(h,FALSE))!=7) ExitProcess(180);
    BOOL (WINAPI *make_caret)(HWND,HBITMAP,int,int)=(void *)GetProcAddress(user,"CreateCaret");
    BOOL (WINAPI *show_caret)(HWND)=(void *)GetProcAddress(user,"ShowCaret");
    BOOL (WINAPI *hide_caret)(HWND)=(void *)GetProcAddress(user,"HideCaret");
    BOOL (WINAPI *move_caret)(int,int)=(void *)GetProcAddress(user,"SetCaretPos");
    BOOL (WINAPI *read_caret)(POINT *)=(void *)GetProcAddress(user,"GetCaretPos");
    BOOL (WINAPI *drop_caret)(void)=(void *)GetProcAddress(user,"DestroyCaret");
    POINT caret;
    if (!make_caret || !show_caret || !hide_caret || !move_caret || !read_caret || !drop_caret ||
        !make_caret(h,NULL,1,17) || !move_caret(10,11) || !show_caret(h) || !read_caret(&caret) ||
        caret.x!=10 || caret.y!=11 || !hide_caret(h) || !drop_caret()) ExitProcess(193);
    HWND (WINAPI *hit)(POINT)=(void *)GetProcAddress(user,"WindowFromPoint");
    HWND (WINAPI *physical)(POINT)=(void *)GetProcAddress(user,"WindowFromPhysicalPoint");
    POINT point={2,2};
    if (!hit || !physical || !ClientToScreen(h,&point) ||
        hit(point)!=h || physical(point)!=h) ExitProcess(179);
    if (GetWindow(h,GW_HWNDFIRST)!=h || GetWindow(h,GW_HWNDNEXT)) ExitProcess(35);
    if (activation!=1234 || GetForegroundWindow()!=h || !SetForegroundWindow(h) ||
        activation!=1234 || GetForegroundWindow()!=h) ExitProcess(15);
    /* SW_SHOW on a sibling keeps keyboard focus in the editor. A child
     * forwards activation to its parent, which can decline the click. */
    HWND editor=CreateWindowW(wc.lpszClassName,L"",WS_CHILD|WS_VISIBLE,2,10,40,30,h,(HMENU)7,self,NULL);
    HWND ruler=CreateWindowW(wc.lpszClassName,L"",WS_CHILD,2,2,40,8,h,(HMENU)8,self,NULL);
    if (!editor || !ruler || SetFocus(editor)!=h || GetFocus()!=editor) ExitProcess(511);
    if (ShowWindow(ruler,SW_SHOW) || !ShowWindow(ruler,SW_SHOW) || GetFocus()!=editor ||
        GetForegroundWindow()!=h || SendMessageW(ruler,WM_MOUSEACTIVATE,(WPARAM)h,
        MAKELPARAM(HTCLIENT,WM_LBUTTONDOWN))!=MA_NOACTIVATE) ExitProcess(512);
    check_scroll_children(h,editor,ruler);
    if (!ShowWindow(editor,SW_HIDE) || GetFocus()!=h || GetForegroundWindow()!=h ||
        !DestroyWindow(ruler) || !DestroyWindow(editor)) ExitProcess(513);
    BOOL (WINAPI *placement)(HWND,WINDOWPLACEMENT *)=(void *)GetProcAddress(user,"GetWindowPlacement");
    BOOL (WINAPI *show_async)(HWND,int)=(void *)GetProcAddress(user,"ShowWindowAsync");
    WINDOWPLACEMENT place={0};
    if (!placement || !show_async || placement(h,&place) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(184);
    place.length=sizeof(place);
    if (!placement(h,&place) || place.showCmd!=SW_SHOWNORMAL ||
        place.rcNormalPosition.left!=18 || place.rcNormalPosition.bottom!=211 ||
        !ShowWindow(h,SW_MINIMIZE) || !placement(h,&place) ||
        place.showCmd!=SW_SHOWMINIMIZED || !show_async(h,SW_RESTORE) ||
        !placement(h,&place) || place.showCmd!=SW_SHOWNORMAL ||
        GetForegroundWindow()!=h || GetFocus()!=h) ExitProcess(185);
    if (!ShowWindow(h,SW_MAXIMIZE) || !placement(h,&place) || place.showCmd!=SW_SHOWMAXIMIZED ||
        place.rcNormalPosition.right!=248 || !ShowWindow(h,SW_RESTORE) ||
        !placement(h,&place) || place.showCmd!=SW_SHOWNORMAL || place.rcNormalPosition.left!=18)
        ExitProcess(186);
    int (WINAPI *set_region)(HWND,HRGN,BOOL)=(void *)GetProcAddress(user,"SetWindowRgn");
    HRGN region=CreateRectRgn(0,0,100,80);
    if (!region || !set_region || !set_region(h,region,FALSE) || DeleteObject(region) ||
        !set_region(h,NULL,TRUE)) ExitProcess(188);
    if (!DestroyWindow(h) || GetForegroundWindow()==h) ExitProcess(15);
    if (!UnregisterClassW((LPCWSTR)MAKEINTATOM(atom),self) || UnregisterClassW(wc.lpszClassName,self) ||
        GetLastError()!=ERROR_CLASS_DOES_NOT_EXIST) ExitProcess(27);
    WNDCLASSA ansi={.lpfnWndProc=position_proc,.hInstance=self,.lpszClassName="GuestPlacement"};
    if (!RegisterClassA(&ansi) || !UnregisterClassW(L"guestplacement",self) ||
        !RegisterClassW(&wc) || !UnregisterClassA("GuestPlacement",self)) ExitProcess(28);
}

static INT_PTR CALLBACK handle(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_INITDIALOG) {
        check_clipboard(hwnd);
        static const GUID setting={0x02731015,0x4510,0x4526,{0x99,0xe6,0xe5,0xa1,0x7e,0xbd,0x1a,0xea}};
        HPOWERNOTIFY power=RegisterPowerSettingNotification(hwnd,&setting,DEVICE_NOTIFY_WINDOW_HANDLE);
        HPOWERNOTIFY resume=RegisterSuspendResumeNotification(hwnd,DEVICE_NOTIFY_WINDOW_HANDLE);
        if (!power || !resume || power==resume || UnregisterPowerSettingNotification(resume) ||
            GetLastError()!=ERROR_INVALID_HANDLE || !UnregisterPowerSettingNotification(power) ||
            UnregisterPowerSettingNotification(power) || !UnregisterSuspendResumeNotification(resume) ||
            RegisterPowerSettingNotification(hwnd,NULL,0) || GetLastError()!=ERROR_INVALID_PARAMETER)
            ExitProcess(38);
        if (WTSRegisterSessionNotification(hwnd,2) || GetLastError()!=ERROR_INVALID_PARAMETER ||
            !WTSRegisterSessionNotification(hwnd,NOTIFY_FOR_THIS_SESSION) ||
            !WTSUnRegisterSessionNotification(hwnd) || WTSUnRegisterSessionNotification(hwnd) ||
            !WTSRegisterSessionNotification(hwnd,NOTIFY_FOR_ALL_SESSIONS))
            ExitProcess(39);
        HANDLE property=(HANDLE)(UINT_PTR)0x89abcdef;
        if (!SetPropW(hwnd,L"GuestProp",property) || GetPropA(hwnd,"guestprop")!=property ||
            RemovePropA(hwnd,"GuestProp")!=property || GetPropW(hwnd,L"GuestProp") ||
            !SetPropA(hwnd,MAKEINTATOM(37),property) || GetPropW(hwnd,(WCHAR *)MAKEINTATOM(37))!=property ||
            RemovePropW(hwnd,(WCHAR *)MAKEINTATOM(37))!=property) ExitProcess(47);
        HWND control=GetDlgItem(hwnd,20);
        WCHAR value[16];
        if (!control || !IsWindow(hwnd) || !SetDlgItemTextW(hwnd,20,L"Line one\r\nTwo") ||
            GetDlgItemTextW(hwnd,20,value,16)!=13 || value[10]!=L'T' ||
            SendMessageW(control,WM_GETTEXTLENGTH,0,0)!=13)
            ExitProcess(1);
        if (EnableWindow(control,FALSE) || !EnableWindow(control,TRUE))
            ExitProcess(2);
        if (lp==1) {
            check_imm_context(hwnd,control);
            EndDialog(hwnd,24);
        }
        return TRUE;
    }
    if (msg==WM_COMMAND && LOWORD(wp)==IDCANCEL) {
        if (!lp || (HWND)lp!=GetDlgItem(hwnd,IDCANCEL)) ExitProcess(3);
        EndDialog(hwnd,42);
        return TRUE;
    }
    return FALSE;
}
static void check_progress(HWND parent,HINSTANCE self)
{
    HWND progress=CreateWindowExW(WS_EX_NOPARENTNOTIFY,L"Msctls_Progress32",L"",
        WS_CHILD|PBS_SMOOTH,0,0,100,16,parent,(HMENU)12,self,NULL);
    WNDCLASSEXW wc={.cbSize=sizeof(wc)};
    if (!progress) ExitProcess(466);
    POINT hit={4,4};
    if (ChildWindowFromPoint(parent,hit)!=progress ||
        ChildWindowFromPointEx(parent,hit,CWP_SKIPINVISIBLE)!=parent ||
        ChildWindowFromPoint(parent,(POINT){-1,4})) ExitProcess(474);
    if (!GetClassInfoExW(NULL,PROGRESS_CLASSW,&wc)) ExitProcess(471);
    if (wc.cbWndExtra!=sizeof(void *) || !(wc.style&CS_GLOBALCLASS)) ExitProcess(472);
    if (!GetWindowLongW(progress,0)) ExitProcess(473);
    if (SendMessageW(progress,PBM_GETRANGE,FALSE,0)!=100 ||
        SendMessageW(progress,PBM_SETRANGE32,0,200)!=MAKELONG(0,100) ||
        SendMessageW(progress,PBM_SETPOS,100,0) ||
        SendMessageW(progress,PBM_GETPOS,0,0)!=100) ExitProcess(467);
    HDC dc=CreateCompatibleDC(NULL);
    BITMAPINFO info={.bmiHeader={sizeof(BITMAPINFOHEADER),100,-16,1,32,BI_RGB}};
    void *pixels;
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,NULL,0);
    HGDIOBJ old=SelectObject(dc,bitmap);
    if (!dc || !bitmap || !old) ExitProcess(468);
    SendMessageW(progress,PBM_SETBARCOLOR,0,RGB(50,120,230));
    SendMessageW(progress,PBM_SETBKCOLOR,0,RGB(242,242,242));
    SendMessageW(progress,WM_PRINTCLIENT,(WPARAM)dc,PRF_CLIENT);
    if (GetPixel(dc,20,8)!=RGB(50,120,230) || GetPixel(dc,80,8)!=RGB(242,242,242)) ExitProcess(469);
    if (SendMessageW(progress,PBM_SETPOS,250,0)!=100 ||
        SendMessageW(progress,PBM_GETPOS,0,0)!=200 ||
        !SelectObject(dc,old) || !DeleteObject(bitmap) || !DeleteDC(dc) ||
        !DestroyWindow(progress)) ExitProcess(470);
}

static HWND tree_parent,tree_child;
static UINT tree_order,tree_creates;
static LPARAM child_move,child_size;
static UINT changing,changed;
static BOOL reject_drop;
static LRESULT CALLBACK tree_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_NCCREATE) {
        if (GetWindowLongW(hwnd,0) || SetWindowLongA(hwnd,0,(LONG)hwnd) ||
            SetWindowLongW(hwnd,5,(LONG)0x80001234) ||
            GetWindowLongA(hwnd,5)!=(LONG)0x80001234) ExitProcess(463);
        SetLastError(0);
        if (SetWindowLongW(hwnd,6,1) || GetLastError()!=ERROR_INVALID_INDEX) ExitProcess(464);
    }
    if (msg==WM_NCDESTROY && (GetWindowLongW(hwnd,0)!=(LONG)hwnd ||
        SetWindowLongW(hwnd,5,0)!=(LONG)0x80001234)) ExitProcess(465);
    if (msg==WM_CREATE) {
        CREATESTRUCTW *cs=(CREATESTRUCTW *)lp;
        if (cs->style&WS_CHILD && (cs->x || cs->y || cs->cx || cs->cy)) ExitProcess(461);
        if (cs->style&WS_POPUP && (cs->x || cs->y || cs->cx!=128 || cs->cy!=96)) ExitProcess(462);
    }
    if (msg==WM_PARENTNOTIFY && LOWORD(wp)==WM_CREATE) {
        if (hwnd!=tree_parent || HIWORD(wp)!=0x1234 || !IsWindow((HWND)lp)) ExitProcess(431);
        tree_creates++;
    }
    if (hwnd==tree_parent && (msg==WM_STYLECHANGING || msg==WM_STYLECHANGED) && (INT)wp==GWL_EXSTYLE) {
        STYLESTRUCT *style=(STYLESTRUCT *)lp;
        DWORD actual=GetWindowLongW(hwnd,GWL_EXSTYLE);
        if (msg==WM_STYLECHANGING) {
            if (actual!=style->styleOld) ExitProcess(458);
            if (reject_drop) style->styleNew&=~WS_EX_ACCEPTFILES;
            changing++;
        } else {
            if (actual!=style->styleNew) ExitProcess(459);
            changed++;
        }
    }
    if (hwnd==tree_child && msg==WM_MOVE) child_move=lp;
    if (hwnd==tree_child && msg==WM_SIZE) child_size=lp;
    if (msg==WM_DESTROY) tree_order=tree_order*10+(hwnd==tree_parent?1:2);
    if (msg==WM_NCDESTROY) tree_order=tree_order*10+(hwnd==tree_parent?4:3);
    return DefWindowProcW(hwnd,msg,wp,lp);
}
static void check_file_drop(HWND hwnd)
{
    HMODULE shell=LoadLibraryW(L"shell32.dll");
    void (WINAPI *accept)(HWND,BOOL)=(void *)required(shell,"DragAcceptFiles");
    BOOL (WINAPI *point)(HDROP,POINT *)=(void *)required(shell,"DragQueryPoint");
    UINT (WINAPI *query_w)(HDROP,UINT,WCHAR *,UINT)=(void *)required(shell,"DragQueryFileW");
    UINT (WINAPI *query_a)(HDROP,UINT,char *,UINT)=(void *)required(shell,"DragQueryFileA");
    void (WINAPI *finish)(HDROP)=(void *)required(shell,"DragFinish");
    LONG initial=GetWindowLongW(hwnd,GWL_EXSTYLE);
    accept(hwnd,TRUE);
    if (GetWindowLongW(hwnd,GWL_EXSTYLE)!=(initial|WS_EX_ACCEPTFILES)) ExitProcess(454);
    accept(hwnd,FALSE);
    if (GetWindowLongW(hwnd,GWL_EXSTYLE)!=initial) ExitProcess(455);
    reject_drop=TRUE;
    accept(hwnd,TRUE);
    if (GetWindowLongW(hwnd,GWL_EXSTYLE)!=initial || changing!=3 || changed!=3) ExitProcess(460);
    reject_drop=FALSE;
    static const WCHAR names[]=L"one\0한글\0";
    HGLOBAL block=GlobalAlloc(GMEM_MOVEABLE|GMEM_ZEROINIT,sizeof(DROPFILES)+sizeof(names));
    DROPFILES *header=GlobalLock(block);
    if (!header) ExitProcess(456);
    header->pFiles=sizeof(*header);
    header->fWide=TRUE;
    header->pt=(POINT){13,42};
    for (int i=0;i<ARRAYSIZE(names);i++) ((WCHAR *)(header+1))[i]=names[i];
    GlobalUnlock(block);
    HDROP drop=(HDROP)block;
    POINT pos;
    WCHAR wide[8];
    char ansi[8];
    if (!point(drop,&pos) || pos.x!=13 || pos.y!=42 || query_w(drop,UINT_MAX,NULL,0)!=2 ||
        query_w(drop,1,wide,8)!=2 || wide[0]!=0xd55c || wide[1]!=0xae00 || wide[2] ||
        query_a(drop,0,ansi,8)!=3 || ansi[0]!='o' || ansi[2]!='e' || ansi[3]) ExitProcess(457);
    finish(drop);
    FreeLibrary(shell);
}
static void check_frame_and_scroll(HWND hwnd)
{
    RECT frame={0,0,120,90},other=frame;
    if (!AdjustWindowRectEx(&frame,WS_OVERLAPPEDWINDOW,FALSE,0) ||
        !AdjustWindowRectExForDpi(&other,WS_OVERLAPPEDWINDOW,FALSE,0,GetDpiForSystem()) ||
        !EqualRect(&frame,&other) || frame.left>=0 || frame.top>=frame.left || frame.right<=120)
        ExitProcess(475);
    SCROLLINFO info={.cbSize=sizeof(info),.fMask=SIF_PAGE|SIF_POS|SIF_RANGE,
                     .nMin=5,.nMax=100,.nPage=10,.nPos=88};
    int lo,hi;
    if (SetScrollInfo(hwnd,SB_VERT,&info,FALSE)!=88 ||
        SetScrollPos(hwnd,SB_VERT,100,FALSE)!=88 || GetScrollPos(hwnd,SB_VERT)!=91 ||
        !GetScrollRange(hwnd,SB_VERT,&lo,&hi) || lo!=5 || hi!=100 ||
        !GetScrollInfo(hwnd,SB_VERT,&info) || info.nPage!=10 || info.nPos!=91 ||
        !ShowScrollBar(hwnd,SB_VERT,FALSE)) ExitProcess(476);
    RECT dirty={4,5,20,24},current;
    ShowWindow(hwnd,SW_SHOWNOACTIVATE);
    check_update_regions(hwnd);
    if (!ValidateRect(hwnd,NULL) || !InvalidateRect(hwnd,&dirty,FALSE) ||
        !GetUpdateRect(hwnd,&current,FALSE) || !EqualRect(&dirty,&current) ||
        !ValidateRect(hwnd,&dirty) || GetUpdateRect(hwnd,NULL,FALSE) ||
        !RedrawWindow(hwnd,NULL,NULL,RDW_INVALIDATE|RDW_NOCHILDREN) ||
        !GetUpdateRect(hwnd,NULL,FALSE) || !ValidateRect(hwnd,NULL)) ExitProcess(477);
    ShowWindow(hwnd,SW_HIDE);
}

static HWND sequence_parent;
static unsigned sequence_step;
static LRESULT CALLBACK creation_sequence(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    static const UINT expected[]={WM_NCCREATE,WM_NCCALCSIZE,WM_CREATE,WM_SIZE,WM_MOVE,
                                  WM_PARENTNOTIFY,WM_SHOWWINDOW};
    if (sequence_parent && sequence_step<ARRAYSIZE(expected)) {
        for (unsigned i=0;i<ARRAYSIZE(expected);i++) {
            if (msg!=expected[i]) continue;
            if (i!=sequence_step++ || (GetWindowLongW(hwnd,GWL_STYLE)&WS_VISIBLE)) ExitProcess(498);
            if (msg==WM_NCCALCSIZE) {
                RECT *r=(RECT *)lp;
                if (wp || r->left!=39 || r->top!=51 || r->right!=143 || r->bottom!=143) ExitProcess(499);
                r->left+=4;
                r->top+=6;
                r->right-=2;
                r->bottom-=1;
                return 0;
            }
            if (msg==WM_CREATE || msg==WM_NCCREATE) {
                CREATESTRUCTW *cs=(CREATESTRUCTW *)lp;
                if (!(cs->style&WS_VISIBLE) || cs->x!=6 || cs->y!=9 || cs->cx!=104 || cs->cy!=92)
                    ExitProcess(504);
            }
            if ((msg==WM_SIZE && lp!=MAKELPARAM(98,85)) || (msg==WM_MOVE && lp!=MAKELPARAM(10,15)) ||
                (msg==WM_PARENTNOTIFY && (hwnd!=sequence_parent || wp!=MAKEWPARAM(WM_CREATE,7))) ||
                (msg==WM_SHOWWINDOW && !wp)) ExitProcess(500);
            break;
        }
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static void check_child_creation(HINSTANCE self)
{
    WNDCLASSW wc={.lpfnWndProc=creation_sequence,.lpszClassName=L"CHILD_ORDER",.hInstance=self};
    if (!RegisterClassW(&wc)) ExitProcess(501);
    sequence_parent=CreateWindowExW(0,wc.lpszClassName,L"",WS_POPUP,33,42,300,220,NULL,NULL,self,NULL);
    HWND child=CreateWindowExW(0,wc.lpszClassName,L"",WS_CHILD|WS_VISIBLE|WS_BORDER|WS_CLIPSIBLINGS|WS_CLIPCHILDREN,
                              6,9,104,92,sequence_parent,(HMENU)7,self,NULL);
    if (!child || sequence_step!=7 || !(GetWindowLongW(child,GWL_STYLE)&WS_VISIBLE) ||
        IsWindowVisible(child) || !DestroyWindow(sequence_parent)) ExitProcess(502);
    sequence_parent=NULL;
    if (!UnregisterClassW(wc.lpszClassName,self)) ExitProcess(503);
}

static void check_window_tree(HINSTANCE self)
{
    WNDCLASSW placeholder={.lpfnWndProc=DefWindowProcW,.lpszClassName=L"ChildPlaceholder",.hInstance=self};
    ATOM atom=RegisterClassW(&placeholder);
    HWND hidden=CreateWindowExW(0,(LPCWSTR)(UINT_PTR)atom,L"",WS_CHILD|WS_CLIPSIBLINGS,0,0,INT_MAX,21,
                               GetDesktopWindow(),(HMENU)59,self,NULL);
    RECT bounds;
    /* Windows clamps this child window's INT_MAX width to an unsigned WORD. */
    if (!atom || !hidden || !GetClientRect(hidden,&bounds) || bounds.bottom!=21 ||
        bounds.right!=65535 || GetDlgCtrlID(hidden)!=59 || !DestroyWindow(hidden))
        ExitProcess(478);
    WNDCLASSW wc={.lpfnWndProc=tree_proc,.cbWndExtra=9,.lpszClassName=L"WindowTree",.hInstance=self};
    if (!RegisterClassW(&wc)) ExitProcess(432);
    tree_parent=CreateWindowExW(0,wc.lpszClassName,L"",WS_POPUP,CW_USEDEFAULT,12,128,96,NULL,NULL,self,NULL);
    if (!tree_parent) ExitProcess(433);
    check_frame_and_scroll(tree_parent);
    check_progress(tree_parent,self);
    check_file_drop(tree_parent);
    tree_child=CreateWindowExW(0,wc.lpszClassName,L"",WS_CHILD,CW_USEDEFAULT,3,CW_USEDEFAULT,5,
                              tree_parent,(HMENU)0x1234,self,NULL);
    if (!tree_child || tree_creates!=1 || GetDlgCtrlID(tree_child)!=0x1234 ||
        (HWND)GetWindowLongPtrW(tree_child,GWLP_HWNDPARENT)!=tree_parent ||
        GetParent(tree_child)!=tree_parent || !IsChild(tree_parent,tree_child) ||
        GetWindow(tree_parent,GW_CHILD)!=tree_child || GetDlgItem(tree_parent,0x1234)!=tree_child) ExitProcess(434);
    HWND nested=CreateWindowExW(WS_EX_NOPARENTNOTIFY,wc.lpszClassName,L"",WS_CHILD,0x8000,4,0x8000,3,
                                tree_child,NULL,self,NULL);
    if (!nested || GetDlgCtrlID(nested) || GetDlgItem(tree_child,0)!=nested ||
        !IsChild(tree_parent,nested) || tree_creates!=1) ExitProcess(435);
    /* Resizing a child with SWP_NOMOVE preserves parent-relative coordinates. */
    if (!SetWindowPos(tree_parent,NULL,33,42,140,130,SWP_NOACTIVATE|SWP_NOZORDER) ||
        !MoveWindow(tree_child,6,9,80,60,FALSE) || !MoveWindow(nested,2,3,19,16,FALSE) ||
        !SetWindowPos(nested,NULL,0,0,20,18,SWP_NOMOVE|SWP_NOACTIVATE|SWP_NOZORDER)) ExitProcess(486);
    if (child_move!=MAKELPARAM(6,9) || child_size!=MAKELPARAM(80,60)) ExitProcess(489);
    /* The parent is hidden throughout. ShowWindow observes this child's
     * style, whereas IsWindowVisible must still account for its ancestors. */
    if (ShowWindow(nested,SW_SHOWNOACTIVATE) || IsWindowVisible(nested) ||
        !ShowWindow(nested,SW_HIDE) || (GetWindowLongW(nested,GWL_STYLE)&WS_VISIBLE))
        ExitProcess(490);
    SendMessageW(nested,WM_SETREDRAW,TRUE,0);
    if (!(GetWindowLongW(nested,GWL_STYLE)&WS_VISIBLE) || IsWindowVisible(nested)) ExitProcess(491);
    SendMessageW(nested,WM_SETREDRAW,FALSE,0);
    if (GetWindowLongW(nested,GWL_STYLE)&WS_VISIBLE) ExitProcess(492);
    POINT origin={0,0};
    if (!ClientToScreen(tree_parent,&origin) || !GetWindowRect(nested,&bounds) ||
        bounds.left!=origin.x+8 || bounds.top!=origin.y+12 ||
        bounds.right!=origin.x+28 || bounds.bottom!=origin.y+30) ExitProcess(487);
    if (!MoveWindow(nested,11,12,0,0,FALSE) || !GetWindowRect(nested,&bounds) ||
        bounds.left!=origin.x+17 || bounds.top!=origin.y+21 ||
        bounds.right!=bounds.left || bounds.bottom!=bounds.top ||
        !GetClientRect(nested,&bounds) || bounds.right || bounds.bottom) ExitProcess(493);
    if (!MoveWindow(nested,2,3,20,18,FALSE) || !GetClientRect(nested,&bounds) ||
        bounds.right!=20 || bounds.bottom!=18) ExitProcess(494);
    if (!DestroyWindow(tree_parent) || tree_order!=122334 || IsWindow(nested) ||
        IsWindow(tree_child) || IsWindow(tree_parent)) ExitProcess(436);
    if (!UnregisterClassW(wc.lpszClassName,self)) ExitProcess(437);
}

static void check_menu_and_text(void)
{
    HMENU menu=CreateMenu();
    if (!menu || !AppendMenuW(menu,MF_STRING,42,L"Item") || GetMenuItemID(menu,0)!=42 ||
        !DestroyMenu(menu)) ExitProcess(438);
    static const WCHAR path[]=L"C:\\Fixture\\ExecuteMetrics.ttf";
    LOGFONTW lf={.lfHeight=-20,.lfCharSet=HANGEUL_CHARSET,.lfFaceName=L"테스트 Sans"};
    if (!AddFontResourceExW(path,FR_PRIVATE,NULL)) ExitProcess(440);
    HFONT font=CreateFontIndirectW(&lf);
    HDC dc=CreateCompatibleDC(NULL);
    HGDIOBJ old=SelectObject(dc,font);
    if (!dc || !font || !old) ExitProcess(441);
    RECT rect={0,0,200,100};
    WCHAR label[]=L"AB한글";
    DRAWTEXTPARAMS params={.cbSize=sizeof(params)};
    UINT flags=DT_CALCRECT|DT_SINGLELINE|DT_NOPREFIX;
    int height=DrawTextW(dc,label,-1,&rect,flags);
    if (height<=0 || rect.right<=0 || rect.bottom!=height ||
        DrawTextExW(dc,label,4,&rect,flags,&params)!=height || params.uiLengthDrawn!=4) ExitProcess(439);
    if (SelectObject(dc,old)!=font || !DeleteObject(font) || !DeleteDC(dc) ||
        !RemoveFontResourceExW(path,FR_PRIVATE,NULL)) ExitProcess(442);
}

void start(void)
{
    check_stock_windows();
    HMODULE self=GetModuleHandleW(NULL);
    check_resources();
    check_font_callbacks();
    check_icon(self);
    check_queue();
    check_menu_and_text();
    check_child_creation(self);
    check_window_tree(self);
    check_position(self);
    check_subclass_lifetime(self);
    check_layered(self);
    HACCEL table=LoadAcceleratorsW(self,MAKEINTRESOURCEW(124));
    ACCEL entry={0};
    if (!table || CopyAcceleratorTableW(table,&entry,1)!=1 || entry.fVirt!=(FVIRTKEY|FCONTROL) ||
        entry.key!='G' || entry.cmd!=77 || !DestroyAcceleratorTable(table) ||
        CopyAcceleratorTableW(table,NULL,0)!=0) ExitProcess(9);
    HCURSOR hand=LoadCursorW(NULL,MAKEINTRESOURCEW(32649));
    CURSORINFO info={sizeof(info)};
    POINT pos;
    HCURSOR old=SetCursor(hand);
    if (!hand || GetCursor()!=hand || ShowCursor(FALSE)!=-1 ||
        !GetCursorInfo(&info) || info.hCursor!=hand || info.flags ||
        !GetCursorPos(&pos) || pos.x!=info.ptScreenPos.x || pos.y!=info.ptScreenPos.y ||
        ShowCursor(TRUE)!=0 || !GetCursorInfo(&info) || info.flags!=CURSOR_SHOWING ||
        SetCursor(old)!=hand) ExitProcess(8);
    if (DialogBoxParamW(self,MAKEINTRESOURCEW(123),NULL,handle,1)!=24) ExitProcess(4);
    HWND child=CreateWindowExW(0,L"ChildPlaceholder",L"Desktop child",WS_CHILD|WS_CLIPSIBLINGS,
                              4,5,26,17,GetDesktopWindow(),(HMENU)59,self,NULL);
    if (!child || GetParent(child)!=GetDesktopWindow() || GetAncestor(child,GA_PARENT)!=GetDesktopWindow() ||
        GetAncestor(child,GA_ROOT)!=child || GetAncestor(child,GA_ROOTOWNER)!=GetDesktopWindow() ||
        GetWindow(child,GW_OWNER)) ExitProcess(479);
    SetLastError(0);
    if (GetWindowLongPtrW(child,GWLP_HWNDPARENT) || GetLastError()) ExitProcess(483);
    RECT child_rect;
    if (!GetClientRect(GetDesktopWindow(),&child_rect) || child_rect.left || child_rect.top ||
        child_rect.right!=GetSystemMetrics(SM_CXSCREEN) ||
        child_rect.bottom!=GetSystemMetrics(SM_CYSCREEN)) ExitProcess(488);
    if (!MoveWindow(child,11,12,29,19,FALSE)) ExitProcess(484);
    if (!GetWindowRect(child,&child_rect) || child_rect.left!=11 || child_rect.top!=12 ||
        child_rect.right!=40 || child_rect.bottom!=31) ExitProcess(485);
    if (EnableWindow(child,FALSE) || !EnableWindow(child,TRUE) ||
        !IsWindowEnabled(child) || IsWindowVisible(child)) ExitProcess(521);
    ShowWindow(child,SW_SHOWNOACTIVATE);
    ShowWindow(child,SW_HIDE);
    if (IsWindowVisible(child)) ExitProcess(480);
    ShowWindow(child,SW_SHOWNOACTIVATE);
    if (!IsWindowVisible(child)) ExitProcess(481);
    if (!InvalidateRect(child,NULL,FALSE) || !GetUpdateRect(child,NULL,FALSE)) ExitProcess(495);
    SendMessageW(child,WM_SETREDRAW,FALSE,0);
    if (IsWindowVisible(child) || GetUpdateRect(child,NULL,FALSE)) ExitProcess(496);
    SendMessageW(child,WM_SETREDRAW,TRUE,0);
    if (!IsWindowVisible(child) || GetUpdateRect(child,NULL,FALSE)) ExitProcess(497);
    INT_PTR code=DialogBoxParamW(self,MAKEINTRESOURCEW(123),NULL,handle,0);
    if (!DestroyWindow(child)) ExitProcess(482);
    ExitProcess((DWORD)code);
}

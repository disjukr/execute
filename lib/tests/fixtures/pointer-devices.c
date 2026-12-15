#include <windows.h>
static unsigned promoted,legacy,btns;
static POINT press;
static LRESULT WINAPI proc(HWND window,UINT id,WPARAM w,LPARAM l)
{
    if (id==WM_POINTERUPDATE || id==WM_POINTERDOWN || id==WM_POINTERUP) {
        POINTER_INFO info;
        if (GET_POINTERID_WPARAM(w)!=1 || !GetPointerInfo(1,&info) ||
            info.hwndTarget!=window || info.pointerType!=PT_MOUSE || info.historyCount!=1 ||
            (SHORT)LOWORD(l)!=info.ptPixelLocation.x || (SHORT)HIWORD(l)!=info.ptPixelLocation.y)
            ExitProcess(19);
        UINT32 entries=0,count=0;
        POINTER_INFO frame;
        POINTER_TOUCH_INFO touch;
        POINTER_PEN_INFO pen;
        UINT32 transform[16];
        if (!GetPointerFrameInfoHistory(1,&entries,&count,NULL) || entries!=1 || count!=1 ||
            !GetPointerFrameInfoHistory(1,&entries,&count,&frame) || frame.frameId!=info.frameId ||
            !GetPointerFrameInfo(1,&count,&frame) || count!=1 || frame.hwndTarget!=window)
            ExitProcess(22);
        entries=0;
        if (!GetPointerInfoHistory(1,&entries,NULL) || entries!=1 ||
            !GetPointerInfoHistory(1,&entries,&frame) || frame.frameId!=info.frameId ||
            GetPointerInfoHistory(1,&entries,NULL) || GetLastError()!=ERROR_INVALID_PARAMETER ||
            GetPointerInfoHistory(1,NULL,&frame) || GetLastError()!=ERROR_INVALID_PARAMETER)
            ExitProcess(24);
        if (GetPointerTouchInfoHistory(1,&entries,&touch) || GetLastError()!=ERROR_DATATYPE_MISMATCH ||
            GetPointerPenInfoHistory(1,&entries,&pen) || GetLastError()!=ERROR_DATATYPE_MISMATCH ||
            GetPointerFrameTouchInfo(1,&count,&touch) || GetLastError()!=ERROR_DATATYPE_MISMATCH ||
            GetPointerFramePenInfo(1,&count,&pen) || GetLastError()!=ERROR_DATATYPE_MISMATCH)
            ExitProcess(25);
        if (GetPointerTouchInfo(1,&touch) || GetLastError()!=ERROR_DATATYPE_MISMATCH ||
            GetPointerPenInfo(1,&pen) || GetLastError()!=ERROR_DATATYPE_MISMATCH ||
            GetPointerFrameTouchInfoHistory(1,&entries,&count,&touch) || GetLastError()!=ERROR_DATATYPE_MISMATCH ||
            GetPointerFramePenInfoHistory(1,&entries,&count,&pen) || GetLastError()!=ERROR_DATATYPE_MISMATCH ||
            GetPointerInputTransform(1,1,transform) || GetLastError()!=ERROR_NO_DATA)
            ExitProcess(23);
        ++promoted;
        if (id==WM_POINTERDOWN) {
            if (!(info.pointerFlags&POINTER_FLAG_FIRSTBUTTON) || !(info.pointerFlags&POINTER_FLAG_DOWN) ||
                info.ButtonChangeType!=POINTER_CHANGE_FIRSTBUTTON_DOWN) ExitProcess(20);
            press=info.ptPixelLocation;
            btns|=1;
        }
        if (id==WM_POINTERUP) {
            if (info.pointerFlags&POINTER_FLAG_FIRSTBUTTON || !(info.pointerFlags&POINTER_FLAG_UP) ||
                info.ButtonChangeType!=POINTER_CHANGE_FIRSTBUTTON_UP || press.x!=info.ptPixelLocation.x ||
                press.y!=info.ptPixelLocation.y) ExitProcess(21);
            btns|=2;
        }
    }
    if (id==WM_LBUTTONDOWN) legacy|=1;
    if (id==WM_LBUTTONUP) legacy|=2;
    return DefWindowProcW(window,id,w,l);
}
void start(void)
{
    UINT count=9;
    POINTER_DEVICE_INFO pointer_device;
    pointer_device.device=(HANDLE)15;
    if (GetPointerDevices(NULL,NULL) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        !GetPointerDevices(&count,NULL) || count) ExitProcess(51);
    count=1;
    if (!GetPointerDevices(&count,&pointer_device) || count || pointer_device.device!=(HANDLE)15)
        ExitProcess(52);
    SetLastError(123);
    if (IsImmersiveProcess(GetCurrentProcess()) || GetLastError()!=123 ||
        IsImmersiveProcess(NULL) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(53);
    count=9;
    RAWINPUTDEVICELIST raw={(HANDLE)15,4};
    RECT device,display;
    POINTER_DEVICE_PROPERTY property;
    LONG data=17;
    SetLastError(123);
    if (GetRawInputDeviceList(NULL,&count,sizeof(raw)) || count || GetLastError()!=123)
        ExitProcess(9);
    count=1;
    if (GetRawInputDeviceList(&raw,&count,sizeof(raw)) || count!=1 ||
        raw.hDevice!=(HANDLE)15 || raw.dwType!=4)
        ExitProcess(10);
    if (GetRawInputDeviceList(NULL,&count,0)!=~0u || GetLastError()!=ERROR_INVALID_PARAMETER ||
        GetRawInputDeviceList(NULL,NULL,sizeof(raw))!=~0u || GetLastError()!=ERROR_NOACCESS)
        ExitProcess(11);
    if (GetPointerDeviceProperties(INVALID_HANDLE_VALUE,&count,&property) ||
        GetLastError()!=ERROR_INVALID_HANDLE || count!=1 ||
        GetPointerDeviceRects(NULL,&device,&display) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        !GetPointerDeviceRects(INVALID_HANDLE_VALUE,&device,&display) ||
        device.left || device.top || display.left || display.top ||
        display.right!=GetSystemMetrics(SM_CXSCREEN) || display.bottom!=GetSystemMetrics(SM_CYSCREEN) ||
        device.right<=display.right || device.bottom<=display.bottom)
        ExitProcess(12);
    if (GetRawPointerDeviceData(1,1,1,&property,&data) ||
        GetLastError()!=ERROR_INVALID_PARAMETER || data!=17)
        ExitProcess(13);
    POINTER_INPUT_TYPE type;
    POINTER_INFO info;
    if (IsMouseInPointerEnabled() || !GetPointerType(1,&type) || type!=PT_MOUSE || GetPointerInfo(1,&info)) ExitProcess(1);
    const WCHAR *command=GetCommandLineW();
    const WCHAR flag[]=L" --thread-pointer";
    UINT length=0;
    while (command[length]) ++length;
    BOOL thread=length>=ARRAYSIZE(flag)-1;
    if (thread) {
        const WCHAR *tail=command+length-(ARRAYSIZE(flag)-1);
        for (UINT i=0;i<ARRAYSIZE(flag)-1;++i) if (tail[i]!=flag[i]) thread=FALSE;
    }
    if (thread) {
        BOOL (WINAPI *enable_thread)(void)=(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),(LPCSTR)2561);
        if (!EnableMouseInPointer(FALSE) || !enable_thread) ExitProcess(14);
        SetLastError(123);
        if (!enable_thread() || IsMouseInPointerEnabled() || !enable_thread() || GetLastError()!=123)
            ExitProcess(15);
    } else {
        if (!EnableMouseInPointer(TRUE) || !IsMouseInPointerEnabled() || !EnableMouseInPointer(TRUE)) ExitProcess(2);
        if (EnableMouseInPointer(FALSE) || GetLastError()!=ERROR_ACCESS_DENIED) ExitProcess(3);
    }
    HINSTANCE inst=GetModuleHandleW(NULL);
    WNDCLASSW class={.lpfnWndProc=proc,.hInstance=inst,.lpszClassName=L"MousePromotion"};
    if (!RegisterClassW(&class)) ExitProcess(4);
    HWND window=CreateWindowExW(0,class.lpszClassName,L"Pointer source",WS_OVERLAPPEDWINDOW,
                         15,15,220,150,NULL,NULL,inst,NULL);
    if (!window) ExitProcess(5);
    MSG msg;
    if (!PostMessageW(window,WM_MOUSEMOVE,0,MAKELPARAM(1,1)) ||
        !PeekMessageW(&msg,window,WM_MOUSEMOVE,WM_MOUSEMOVE,PM_REMOVE) || promoted) ExitProcess(6);
    ShowWindow(window,SW_SHOW);
    while ((btns!=3 || legacy!=3) && GetMessageW(&msg,NULL,0,0)>0) DispatchMessageW(&msg);
    if (promoted<2 || btns!=3 || legacy!=3) ExitProcess(8);
    DestroyWindow(window);
    ExitProcess(42);
}

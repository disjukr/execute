#include <windows.h>
#include <dcomp.h>

static HWND target_hwnd, upper_hwnd, lower_hwnd;
static IDCompositionDesktopDevice *device;
static IDCompositionVisual2 *root, *upper, *lower;
static IDCompositionTarget *target;
static BOOL green;

static void require(bool check, unsigned error) { if (!check) ExitProcess(error); }
extern "C" __declspec(dllimport) int _cputs(const char *);

static LRESULT CALLBACK procedure(HWND hwnd,UINT message,WPARAM w,LPARAM l)
{
    if (message==WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(hwnd,&ps);
        COLORREF color=hwnd==upper_hwnd ? (green ? RGB(0,255,0) : RGB(255,0,0))
                     : hwnd==lower_hwnd ? RGB(255,255,0) : RGB(0,0,255);
        HBRUSH brush=CreateSolidBrush(color);
        FillRect(dc,&ps.rcPaint,brush);
        DeleteObject(brush);
        EndPaint(hwnd,&ps);
        return 0;
    }
    if (message==WM_KEYDOWN && hwnd==target_hwnd) {
        switch (w) {
        case 'A':
            require(SUCCEEDED(upper->SetOffsetX(7)),10);
            require(SUCCEEDED(root->SetOffsetY(9)),11);
            require(SUCCEEDED(root->AddVisual(lower,TRUE,nullptr)),12);
            require(SUCCEEDED(root->AddVisual(upper,TRUE,lower)),13);
            require(FAILED(upper->AddVisual(root,TRUE,nullptr)),14);
            require(FAILED(target->SetRoot(upper)),15);
            require(SUCCEEDED(target->SetRoot(root)),16);
            _cputs("staged\n");
            return 0;
        case 'B':
            require(SUCCEEDED(device->Commit()),17);
            _cputs("committed\n");
            return 0;
        case 'C':
            green=TRUE;
            InvalidateRect(upper_hwnd,nullptr,FALSE);
            require(SUCCEEDED(upper->SetOffsetX(10)),18);
            require(SUCCEEDED(device->Commit()),19);
            _cputs("repaint\n");
            return 0;
        case 'D':
            DestroyWindow(upper_hwnd);
            _cputs("destroyed\n");
            return 0;
        case 'E': {
            require(target->Release()==0,20);
            target=nullptr;
            require(SUCCEEDED(device->CreateTargetForHwnd(target_hwnd,FALSE,&target)),21);
            target->Release();
            _cputs("released\n");
            return 0;
        }
        case 'Q':
            lower->Release();
            upper->Release();
            root->Release();
            device->Release();
            ExitProcess(42);
        }
    }
    return DefWindowProcW(hwnd,message,w,l);
}

extern "C" void start(void)
{
    require(SUCCEEDED(DCompositionCreateDevice2(nullptr,__uuidof(IDCompositionDesktopDevice),
        reinterpret_cast<void**>(&device))),1);
    IDCompositionDevice *legacy=nullptr;
    require(SUCCEEDED(device->QueryInterface(__uuidof(IDCompositionDevice),
        reinterpret_cast<void**>(&legacy))),2);
    IUnknown *a=nullptr,*b=nullptr;
    require(SUCCEEDED(device->QueryInterface(__uuidof(IUnknown),reinterpret_cast<void**>(&a))) &&
            SUCCEEDED(legacy->QueryInterface(__uuidof(IUnknown),reinterpret_cast<void**>(&b))) && a==b,3);
    a->Release();
    b->Release();
    legacy->Release();

    IDCompositionSurface *no_surface=reinterpret_cast<IDCompositionSurface*>(1);
    require(device->CreateSurface(16,12,DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_ALPHA_MODE_IGNORE,
                                   &no_surface)==E_INVALIDARG && !no_surface,4);
    WNDCLASSW wc{};
    wc.lpfnWndProc=procedure;
    wc.lpszClassName=L"DComp fixture";
    require(RegisterClassW(&wc)!=0,5);
    target_hwnd=CreateWindowExW(0,wc.lpszClassName,L"Composition target",WS_VISIBLE|WS_OVERLAPPEDWINDOW,
        10,10,80,55,nullptr,nullptr,nullptr,nullptr);
    upper_hwnd=CreateWindowExW(WS_EX_LAYERED,wc.lpszClassName,L"Composition upper",WS_VISIBLE|WS_POPUP,
        120,10,24,18,nullptr,nullptr,nullptr,nullptr);
    lower_hwnd=CreateWindowExW(WS_EX_LAYERED,wc.lpszClassName,L"Composition lower",WS_VISIBLE|WS_POPUP,
        200,10,24,18,nullptr,nullptr,nullptr,nullptr);
    require(target_hwnd && upper_hwnd && lower_hwnd,6);
    require(SUCCEEDED(device->CreateTargetForHwnd(target_hwnd,FALSE,&target)),7);
    IDCompositionTarget *duplicate=reinterpret_cast<IDCompositionTarget*>(1);
    require(FAILED(device->CreateTargetForHwnd(target_hwnd,FALSE,&duplicate)) && !duplicate,8);
    IUnknown *wrapper=reinterpret_cast<IUnknown*>(1);
    require(FAILED(device->CreateSurfaceFromHwnd(target_hwnd,&wrapper)) && !wrapper,9);
    require(SUCCEEDED(device->CreateVisual(&root)) && SUCCEEDED(device->CreateVisual(&upper)) &&
            SUCCEEDED(device->CreateVisual(&lower)),22);
    require(SUCCEEDED(device->CreateSurfaceFromHwnd(upper_hwnd,&wrapper)),23);
    require(SUCCEEDED(upper->SetContent(wrapper)),24);
    wrapper->Release();
    require(SUCCEEDED(device->CreateSurfaceFromHwnd(lower_hwnd,&wrapper)),25);
    require(SUCCEEDED(lower->SetContent(wrapper)),26);
    wrapper->Release();
    MSG msg;
    while (GetMessageW(&msg,nullptr,0,0)>0) DispatchMessageW(&msg);
    ExitProcess(27);
}

#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <dxgi.h>

void start(void)
{
    static const struct { const WCHAR *dll; const char *symbol; } exports[] = {
        {L"comctl32.dll", "ImageList_Create"}, {L"comdlg32.dll", "GetFileTitleW"},
        {L"propsys.dll", "PSGetPropertyDescription"}, {L"combase.dll", "WindowsCreateString"},
        {L"ole32.dll", "CoTaskMemAlloc"}, {L"dxgi.dll", "CreateDXGIFactory1"},
        {L"d3d9.dll", "Direct3DCreate9"},
    };
    FARPROC funcs[ARRAYSIZE(exports)];
    for (unsigned i=0;i<ARRAYSIZE(exports);i++) {
        HMODULE dll=LoadLibraryW(exports[i].dll);
        if (!dll || !(funcs[i]=GetProcAddress(dll,exports[i].symbol))) ExitProcess(10+i);
    }
    WCHAR title[16];
    if (((short (WINAPI *)(LPCWSTR,LPWSTR,WORD))funcs[1])(L"C:\\test.txt",title,16)
            || title[0]!='t' || title[8]) ExitProcess(20);
    void *mem=((void *(WINAPI *)(SIZE_T))funcs[4])(16);
    if (!mem) ExitProcess(21);
    ((void (WINAPI *)(void *))GetProcAddress(GetModuleHandleW(L"combase.dll"),"CoTaskMemFree"))(mem);
    static const GUID factory_id={0x770aae78,0xf26f,0x4dba,{0xa8,0x29,0x25,0x3c,0x83,0xd1,0xb3,0x87}};
    IDXGIFactory1 *factory=NULL;
    if (FAILED(((HRESULT (WINAPI *)(REFIID,void **))funcs[5])(&factory_id,(void **)&factory))) ExitProcess(22);
    IDXGIAdapter1 *adapter=NULL;
    HRESULT hr=IDXGIFactory1_EnumAdapters1(factory,0,&adapter);
    if (SUCCEEDED(hr)) IDXGIAdapter1_Release(adapter);
    else if (hr!=DXGI_ERROR_NOT_FOUND) ExitProcess(23);
    IDXGIFactory1_Release(factory);
    IDirect3D9 *d3d=((IDirect3D9 *(WINAPI *)(UINT))funcs[6])(D3D_SDK_VERSION);
    if (!d3d) ExitProcess(24);
    const WCHAR *cmd=GetCommandLineW();
    while (*cmd && *cmd!=' ') ++cmd;
    if (*cmd && cmd[1]=='G') {
        WNDCLASSW wc={.lpfnWndProc=DefWindowProcW,.lpszClassName=L"BundledD3D9"};
        if (!RegisterClassW(&wc)) ExitProcess(25);
        HWND hwnd=CreateWindowExW(0,wc.lpszClassName,L"D3D9",WS_POPUP|WS_VISIBLE,0,0,16,16,NULL,NULL,NULL,NULL);
        D3DPRESENT_PARAMETERS pp={.BackBufferWidth=16,.BackBufferHeight=16,.BackBufferFormat=D3DFMT_X8R8G8B8,
            .BackBufferCount=1,.SwapEffect=D3DSWAPEFFECT_DISCARD,.Windowed=TRUE,.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE};
        IDirect3DDevice9 *device=NULL;
        if (!hwnd || FAILED(IDirect3D9_CreateDevice(d3d,0,D3DDEVTYPE_HAL,hwnd,
                D3DCREATE_SOFTWARE_VERTEXPROCESSING,&pp,&device))) ExitProcess(26);
        if (FAILED(IDirect3DDevice9_Clear(device,0,NULL,D3DCLEAR_TARGET,0xff4488cc,1,0))) ExitProcess(27);
        if (FAILED(IDirect3DDevice9_Present(device,NULL,NULL,NULL,NULL))) ExitProcess(28);
        IDirect3DDevice9_Release(device);
        DestroyWindow(hwnd);
    }
    IDirect3D9_Release(d3d);
    ExitProcess(42);
}

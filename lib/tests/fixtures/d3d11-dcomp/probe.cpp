#include <windows.h>
#include <d3d11.h>
#include <dcomp.h>

extern "C" __declspec(dllimport) int _cputs(const char *);

static ID3D11Device *device;
static IUnknown *device_identity;
static IDCompositionDesktopDevice *scene;
static IDCompositionSurface *surface;
static ID3D11Texture2D *update;

static void require(bool pass, UINT code) { if (!pass) ExitProcess(code); }

static IUnknown *identity(IUnknown *object, UINT code)
{
    IUnknown *result = nullptr;
    require(object && object->QueryInterface(__uuidof(IUnknown), (void **)&result) == S_OK && result, code);
    return result;
}

static void begin_color(UINT bgra)
{
    POINT offset;
    require(surface->BeginDraw(nullptr, __uuidof(ID3D11Texture2D), (void **)&update, &offset) == S_OK && update, 108);

    ID3D11Resource *resource;
    require(update->QueryInterface(__uuidof(ID3D11Resource), (void **)&resource) == S_OK && resource, 109);
    IUnknown *texture_identity = identity(update, 110);
    IUnknown *resource_identity = identity(resource, 111);
    require(texture_identity == resource_identity, 112);
    texture_identity->Release();
    resource_identity->Release();

    ID3D11Device *owner = nullptr;
    update->GetDevice(&owner);
    IUnknown *owner_identity = identity(owner, 113);
    require(owner_identity == device_identity, 114);
    owner_identity->Release();
    ID3D11DeviceContext *context = nullptr;
    owner->GetImmediateContext(&context);
    require(context && context->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE, 115);
    ID3D11Device *context_owner = nullptr;
    context->GetDevice(&context_owner);
    IUnknown *context_identity = identity(context_owner, 116);
    require(context_identity == device_identity, 117);
    context_identity->Release();
    context_owner->Release();

    D3D11_TEXTURE2D_DESC desc;
    update->GetDesc(&desc);
    // Windows may return an atlas offset rather than a separate 1x1 texture.
    require(offset.x >= 0 && offset.y >= 0 && (UINT)offset.x < desc.Width &&
            (UINT)offset.y < desc.Height, 118);
    const D3D11_BOX box = {(UINT)offset.x, (UINT)offset.y, 0,
                          (UINT)offset.x + 1, (UINT)offset.y + 1, 1};
    context->UpdateSubresource(resource, 0, &box, &bgra, sizeof(bgra), sizeof(bgra));
    context->Release();
    owner->Release();
    resource->Release();
    require(device->GetDeviceRemovedReason() == S_OK, 119);
}

static LRESULT CALLBACK wndproc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_PAINT)
    {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(hwnd, &paint);
        HBRUSH blue = CreateSolidBrush(RGB(0, 0, 255));
        FillRect(dc, &paint.rcPaint, blue);
        DeleteObject(blue);
        EndPaint(hwnd, &paint);
        return 0;
    }
    if (message == WM_KEYDOWN)
    {
        switch (wparam)
        {
            case 'K':
                begin_color(0xffaa1144);
                _cputs("public-update\n");
                return 0;
            case 'E':
                require(surface->EndDraw() == S_OK, 120);
                update->Release();
                update = nullptr;
                _cputs("public-end\n");
                return 0;
            case 'C':
                require(scene->Commit() == S_OK, 121);
                _cputs("public-commit\n");
                return 0;
            case 'Q':
                PostQuitMessage(42);
                return 0;
        }
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

extern "C" void start(void)
{
    HMODULE module = LoadLibraryW(L"d3d11.dll");
    require(module, 101);
    const auto create_device = reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(
        GetProcAddress(module, "D3D11CreateDevice"));
    require(create_device, 102);

    // Installed WinUI Windowing.Core requests WARP, BGRA, default feature
    // levels, a returned feature level and no returned immediate context.
    D3D_FEATURE_LEVEL selected;
    require(create_device(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                          nullptr, 0, D3D11_SDK_VERSION, &device, &selected, nullptr) == S_OK && device, 103);
    require(selected == device->GetFeatureLevel(), 104);
    device_identity = identity(device, 105);
    IDXGIDevice *dxgi;
    require(device->QueryInterface(__uuidof(IDXGIDevice), (void **)&dxgi) == S_OK && dxgi, 106);
    IUnknown *dxgi_identity = identity(dxgi, 106);
    require(device_identity == dxgi_identity, 106);
    dxgi_identity->Release();
    dxgi->Release();

    HMODULE composition = LoadLibraryW(L"dcomp.dll");
    using Factory = decltype(&DCompositionCreateDevice3);
    const auto create_scene = composition ? reinterpret_cast<Factory>(
        GetProcAddress(composition, "DCompositionCreateDevice3")) : nullptr;
    require(create_scene, 107);
    // Device3's factory takes an older public IID; Device3 itself is acquired
    // by QI. The desktop IID supplies the HWND target used by this fixture.
    require(create_scene(device_identity, __uuidof(IDCompositionDesktopDevice),
                         (void **)&scene) == S_OK && scene, 107);
    IDCompositionDevice3 *device3;
    require(scene->QueryInterface(__uuidof(IDCompositionDevice3), (void **)&device3) == S_OK && device3, 122);
    require(device3->CreateSurface(1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_IGNORE,
                                   &surface) == S_OK && surface, 123);
    device3->Release();

    WNDCLASSW wc = {};
    wc.lpfnWndProc = wndproc;
    wc.lpszClassName = L"ExecutePublicD3D11Texture";
    require(RegisterClassW(&wc) != 0, 124);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"D3D11 / DirectComposition", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                0, 0, 120, 110, nullptr, nullptr, nullptr, nullptr);
    IDCompositionTarget *target;
    IDCompositionVisual2 *visual;
    require(hwnd && scene->CreateTargetForHwnd(hwnd, TRUE, &target) == S_OK && target &&
            scene->CreateVisual(&visual) == S_OK && visual &&
            visual->SetContent(surface) == S_OK && visual->SetOffsetX(4) == S_OK &&
            visual->SetOffsetY(3) == S_OK && target->SetRoot(visual) == S_OK &&
            scene->Commit() == S_OK, 125);
    InvalidateRect(hwnd, nullptr, FALSE);
    _cputs("public-ready\n");

    MSG message;
    int result;
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) DispatchMessageW(&message);
    target->Release();
    visual->Release();
    surface->Release();
    scene->Release();
    device_identity->Release();
    device->Release();
    ExitProcess(result == 0 ? (UINT)message.wParam : 126);
}

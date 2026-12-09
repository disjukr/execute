/* Ordinary D3D9 X8 reference. No Execute fixture, bridge or raster hooks. */
#define COBJMACROS
#define STRICT
#include <windows.h>
#include <d3d9.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define MASK_ALL (D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | \
    D3DCOLORWRITEENABLE_BLUE | D3DCOLORWRITEENABLE_ALPHA)
#define MASK_RB (D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_BLUE)

static int failure(const char *label, HRESULT hr)
{
    fprintf(stderr, "FAIL %s hr=%08lx\n", label, (unsigned long)(uint32_t)hr);
    return 1;
}

static int unsupported(const char *label, HRESULT hr)
{
    printf("SKIP %s hr=%08lx\n", label, (unsigned long)(uint32_t)hr);
    return 77;
}

#define CHECK(call) do { HRESULT result__ = (call); if (FAILED(result__)) \
    { outcome = failure(#call, result__); goto done; } } while (0)
#define VERIFY(condition, label) do { if (!(condition)) \
    { outcome = failure(label, E_FAIL); goto done; } } while (0)

static LRESULT CALLBACK own_window(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

static void pump(void)
{
    MSG message;
    while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE))
    {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

static HRESULT triangle(IDirect3DDevice9 *device, D3DCOLOR color)
{
    struct vertex { float x, y, z, rhw; D3DCOLOR color; };
    const struct vertex points[] = {{0,0,0,1,color}, {31,0,0,1,color}, {0,23,0,1,color}};
    HRESULT hr, end;
    if (FAILED(hr = IDirect3DDevice9_SetFVF(device, D3DFVF_XYZRHW | D3DFVF_DIFFUSE))
            || FAILED(hr = IDirect3DDevice9_SetRenderState(device, D3DRS_CULLMODE, D3DCULL_NONE))
            || FAILED(hr = IDirect3DDevice9_SetRenderState(device, D3DRS_ZENABLE, D3DZB_FALSE))
            || FAILED(hr = IDirect3DDevice9_BeginScene(device)))
        return hr;
    hr = IDirect3DDevice9_DrawPrimitiveUP(device, D3DPT_TRIANGLELIST, 1, points, sizeof(points[0]));
    end = IDirect3DDevice9_EndScene(device);
    return FAILED(hr) ? hr : end;
}

static HRESULT sample(IDirect3DDevice9 *device, const char *label, DWORD wanted_in, DWORD wanted_out)
{
    IDirect3DSurface9 *back = NULL, *copy = NULL;
    D3DSURFACE_DESC desc;
    D3DLOCKED_RECT rect;
    HRESULT hr;
    DWORD inside, outside;
    if (FAILED(hr = IDirect3DDevice9_GetBackBuffer(device, 0, 0, D3DBACKBUFFER_TYPE_MONO, &back))
            || FAILED(hr = IDirect3DSurface9_GetDesc(back, &desc)))
        goto done;
    if (desc.Format != D3DFMT_X8R8G8B8 || desc.Width <= 31 || desc.Height <= 23)
    {
        hr = E_UNEXPECTED;
        goto done;
    }
    if (FAILED(hr = IDirect3DDevice9_CreateOffscreenPlainSurface(device,
            desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &copy, NULL))
            || FAILED(hr = IDirect3DDevice9_GetRenderTargetData(device, back, copy))
            || FAILED(hr = IDirect3DSurface9_LockRect(copy, &rect, NULL, D3DLOCK_READONLY)))
        goto done;
    if (rect.Pitch <= (INT)(31 * sizeof(DWORD)))
    {
        (void)IDirect3DSurface9_UnlockRect(copy);
        hr = E_UNEXPECTED;
        goto done;
    }
    memcpy(&inside, (const BYTE *)rect.pBits + rect.Pitch * 2 + 2 * sizeof(DWORD), sizeof(inside));
    memcpy(&outside, (const BYTE *)rect.pBits + rect.Pitch * 23 + 31 * sizeof(DWORD), sizeof(outside));
    if (FAILED(hr = IDirect3DSurface9_UnlockRect(copy))) goto done;
    printf("pixels case=%s inside=%06lx outside=%06lx x_bits=%02lx,%02lx\n", label,
            (unsigned long)(inside & 0xffffff), (unsigned long)(outside & 0xffffff),
            (unsigned long)(inside >> 24), (unsigned long)(outside >> 24));
    /* X8 bits are not a writable alpha channel; log rather than assert them. */
    hr = (inside & 0xffffff) == wanted_in && (outside & 0xffffff) == wanted_out ? S_OK : E_FAIL;
done:
    if (copy) IDirect3DSurface9_Release(copy);
    if (back) IDirect3DSurface9_Release(back);
    return hr;
}

static void report_reset(const char *label, IDirect3DDevice9 *device, HRESULT result,
        const D3DPRESENT_PARAMETERS *requested, const D3DPRESENT_PARAMETERS *returned)
{
    DWORD mask = 0xdeadbeef;
    const HRESULT cooperative = IDirect3DDevice9_TestCooperativeLevel(device);
    printf("reset case=%s hr=%08lx cooperative=%08lx requested=%u,%u,%u,%u returned=%u,%u,%u,%u\n",
            label, (unsigned long)(uint32_t)result, (unsigned long)(uint32_t)cooperative,
            requested->BackBufferWidth, requested->BackBufferHeight,
            (unsigned)requested->BackBufferFormat, requested->BackBufferCount,
            returned->BackBufferWidth, returned->BackBufferHeight,
            (unsigned)returned->BackBufferFormat, returned->BackBufferCount);
    /* Only TestCooperativeLevel, Release and Reset are valid after a failure. */
    if (SUCCEEDED(result) && SUCCEEDED(cooperative))
    {
        const HRESULT mask_hr = IDirect3DDevice9_GetRenderState(device, D3DRS_COLORWRITEENABLE, &mask);
        printf("reset-mask hr=%08lx mask=%08lx\n", (unsigned long)(uint32_t)mask_hr, (unsigned long)mask);
    }
}

int main(void)
{
    static const WCHAR window_class[] = L"ExecuteD3D9NativeReference";
    HINSTANCE module = GetModuleHandleW(NULL);
    const WNDCLASSW wc = {.lpfnWndProc = own_window, .hInstance = module, .lpszClassName = window_class};
    IDirect3D9 *d3d = NULL;
    IDirect3DDevice9 *device = NULL;
    IDirect3DSurface9 *held = NULL;
    D3DDISPLAYMODE desktop;
    D3DADAPTER_IDENTIFIER9 adapter;
    D3DCAPS9 factory_caps, device_caps;
    D3DDEVICE_CREATION_PARAMETERS creation;
    D3DSURFACE_DESC desc;
    D3DVIEWPORT9 viewport;
    RECT scissor;
    HWND hwnd = NULL;
    const HWND original_foreground = GetForegroundWindow();
    DWORD mask = 0;
    HRESULT hr, x8_type, unknown_type, x8_surface;
    int outcome = 1;
    D3DPRESENT_PARAMETERS pp = {.BackBufferFormat = D3DFMT_X8R8G8B8,
        .SwapEffect = D3DSWAPEFFECT_DISCARD, .Windowed = TRUE,
        .PresentationInterval = D3DPRESENT_INTERVAL_DEFAULT};
    D3DPRESENT_PARAMETERS requested;

    if (!(d3d = Direct3DCreate9(D3D_SDK_VERSION))) return unsupported("Direct3DCreate9", D3DERR_NOTAVAILABLE);
    if (!IDirect3D9_GetAdapterCount(d3d))
    {
        outcome = unsupported("default-adapter", D3DERR_NOTAVAILABLE);
        goto done;
    }
    CHECK(IDirect3D9_GetAdapterIdentifier(d3d, D3DADAPTER_DEFAULT, 0, &adapter));
    printf("driver adapter=%.*s vendor=%04lx device=%04lx driver=%u.%u.%u.%u\n",
            (int)sizeof(adapter.Description), adapter.Description, (unsigned long)adapter.VendorId,
            (unsigned long)adapter.DeviceId, HIWORD(adapter.DriverVersion.HighPart), LOWORD(adapter.DriverVersion.HighPart),
            HIWORD(adapter.DriverVersion.LowPart), LOWORD(adapter.DriverVersion.LowPart));
    CHECK(IDirect3D9_GetAdapterDisplayMode(d3d, D3DADAPTER_DEFAULT, &desktop));
    x8_type = IDirect3D9_CheckDeviceType(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, desktop.Format,
            D3DFMT_X8R8G8B8, TRUE);
    unknown_type = IDirect3D9_CheckDeviceType(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, desktop.Format,
            D3DFMT_UNKNOWN, TRUE);
    x8_surface = IDirect3D9_CheckDeviceFormat(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, desktop.Format,
            D3DUSAGE_RENDERTARGET, D3DRTYPE_SURFACE, D3DFMT_X8R8G8B8);
    hr = IDirect3D9_GetDeviceCaps(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &factory_caps);
    printf("adapter count=%u desktop=%u,%u,%u check_x8=%08lx check_unknown=%08lx check_x8_rt=%08lx caps=%08lx\n",
            IDirect3D9_GetAdapterCount(d3d), desktop.Width, desktop.Height, (unsigned)desktop.Format,
            (unsigned long)(uint32_t)x8_type, (unsigned long)(uint32_t)unknown_type,
            (unsigned long)(uint32_t)x8_surface, (unsigned long)(uint32_t)hr);
    if (x8_type == D3DERR_NOTAVAILABLE || x8_surface == D3DERR_NOTAVAILABLE || hr == D3DERR_NOTAVAILABLE)
    {
        outcome = unsupported("x8-windowed-HAL", D3DERR_NOTAVAILABLE);
        goto done;
    }
    VERIFY(SUCCEEDED(x8_type) && SUCCEEDED(unknown_type) && SUCCEEDED(x8_surface) && SUCCEEDED(hr), "negotiation");
    if (!(factory_caps.PrimitiveMiscCaps & D3DPMISCCAPS_COLORWRITEENABLE))
    {
        outcome = unsupported("color-write-cap", D3DERR_NOTAVAILABLE);
        goto done;
    }
    VERIFY(RegisterClassW(&wc), "RegisterClassW");
    hwnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, window_class, L"D3D9 X8 reference", WS_POPUP,
            32, 32, 64, 48, NULL, NULL, module, NULL);
    VERIFY(hwnd != NULL, "CreateWindowExW");
    /* Keep the HWND hidden for this backbuffer-only reference. */
    pump();
    pp.hDeviceWindow = hwnd;
    CHECK(IDirect3D9_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd,
            D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_NOWINDOWCHANGES, &pp, &device));
    CHECK(IDirect3DDevice9_GetDeviceCaps(device, &device_caps));
    CHECK(IDirect3DDevice9_GetCreationParameters(device, &creation));
    CHECK(IDirect3DDevice9_GetBackBuffer(device, 0, 0, D3DBACKBUFFER_TYPE_MONO, &held));
    CHECK(IDirect3DSurface9_GetDesc(held, &desc));
    IDirect3DSurface9_Release(held);
    held = NULL;
    printf("create x8=%u,%u,%u returned=%u,%u,%u,%u caps=%08lx,%08lx\n", desc.Width, desc.Height,
            (unsigned)desc.Format, pp.BackBufferWidth, pp.BackBufferHeight, (unsigned)pp.BackBufferFormat,
            pp.BackBufferCount, (unsigned long)factory_caps.PrimitiveMiscCaps, (unsigned long)device_caps.PrimitiveMiscCaps);
    VERIFY(desc.Width == 64 && desc.Height == 48 && desc.Format == D3DFMT_X8R8G8B8
            && creation.AdapterOrdinal == D3DADAPTER_DEFAULT && creation.hFocusWindow == hwnd
            && creation.DeviceType == D3DDEVTYPE_HAL
            && (device_caps.PrimitiveMiscCaps & D3DPMISCCAPS_COLORWRITEENABLE), "created X8/caps");
    CHECK(IDirect3DDevice9_GetRenderState(device, D3DRS_COLORWRITEENABLE, &mask));
    VERIFY(mask == MASK_ALL, "initial mask");
    CHECK(IDirect3DDevice9_SetRenderState(device, D3DRS_COLORWRITEENABLE, MASK_RB));
    CHECK(IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_TARGET, 0x750a141e, 1, 0));
    CHECK(triangle(device, 0x20be8c5a));
    CHECK(sample(device, "red-blue", 0xbe145a, 0x0a141e));
    CHECK(IDirect3DDevice9_Present(device, NULL, NULL, NULL, NULL));

    CHECK(IDirect3DDevice9_SetRenderState(device, D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_ALPHA));
    CHECK(IDirect3DDevice9_GetRenderState(device, D3DRS_COLORWRITEENABLE, &mask));
    VERIFY(mask == D3DCOLORWRITEENABLE_ALPHA, "logical alpha");
    CHECK(IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_TARGET, 0x40112233, 1, 0));
    CHECK(triangle(device, 0xfaff00ff));
    CHECK(sample(device, "alpha-only", 0x112233, 0x112233));
    CHECK(IDirect3DDevice9_SetRenderState(device, D3DRS_COLORWRITEENABLE, 0));
    CHECK(IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_TARGET, 0x90667788, 1, 0));
    CHECK(sample(device, "zero-mask-clear", 0x667788, 0x667788));
    CHECK(IDirect3DDevice9_Present(device, NULL, NULL, NULL, NULL));

    VERIFY(SetWindowPos(hwnd, NULL, 0, 0, 96, 72, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE), "SetWindowPos");
    pump();
    requested = (D3DPRESENT_PARAMETERS){.BackBufferFormat = D3DFMT_X8R8G8B8,
        .SwapEffect = D3DSWAPEFFECT_DISCARD, .Windowed = TRUE, .hDeviceWindow = hwnd,
        .PresentationInterval = D3DPRESENT_INTERVAL_DEFAULT};
    CHECK(IDirect3DDevice9_GetBackBuffer(device, 0, 0, D3DBACKBUFFER_TYPE_MONO, &held));
    pp = requested;
    hr = IDirect3DDevice9_Reset(device, &pp);
    report_reset("held-back-buffer", device, hr, &requested, &pp);
    IDirect3DSurface9_Release(held);
    held = NULL;
    VERIFY(FAILED(hr), "Reset must not retire a referenced backbuffer");

    pp = requested;
    hr = IDirect3DDevice9_Reset(device, &pp);
    report_reset("released-back-buffer", device, hr, &requested, &pp);
    if (FAILED(hr)) { outcome = failure("Reset after releasing backbuffer", hr); goto done; }
    CHECK(IDirect3DDevice9_TestCooperativeLevel(device));
    CHECK(IDirect3DDevice9_GetRenderState(device, D3DRS_COLORWRITEENABLE, &mask));
    CHECK(IDirect3DDevice9_GetViewport(device, &viewport));
    CHECK(IDirect3DDevice9_GetScissorRect(device, &scissor));
    CHECK(IDirect3DDevice9_GetBackBuffer(device, 0, 0, D3DBACKBUFFER_TYPE_MONO, &held));
    CHECK(IDirect3DSurface9_GetDesc(held, &desc));
    IDirect3DSurface9_Release(held);
    held = NULL;
    printf("reset-state actual=%u,%u,%u viewport=%lu,%lu,%lu,%lu,%.1f,%.1f scissor=%ld,%ld,%ld,%ld\n",
            desc.Width, desc.Height, (unsigned)desc.Format, (unsigned long)viewport.X, (unsigned long)viewport.Y,
            (unsigned long)viewport.Width, (unsigned long)viewport.Height, viewport.MinZ, viewport.MaxZ,
            scissor.left, scissor.top, scissor.right, scissor.bottom);
    VERIFY(mask == MASK_ALL && desc.Width == 96 && desc.Height == 72 && desc.Format == D3DFMT_X8R8G8B8
            && !viewport.X && !viewport.Y && viewport.Width == desc.Width && viewport.Height == desc.Height
            && viewport.MinZ == 0 && viewport.MaxZ == 1 && !scissor.left && !scissor.top
            && scissor.right == (LONG)desc.Width && scissor.bottom == (LONG)desc.Height, "Reset state defaults");
    CHECK(IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_TARGET, 0x750a141e, 1, 0));
    CHECK(triangle(device, 0x20be8c5a));
    CHECK(sample(device, "reset-default", 0xbe8c5a, 0x0a141e));
    CHECK(IDirect3DDevice9_Present(device, NULL, NULL, NULL, NULL));
    outcome = 0;
done:
    if (held) IDirect3DSurface9_Release(held);
    if (device) IDirect3DDevice9_Release(device);
    if (hwnd)
    {
        const HWND final_foreground = GetForegroundWindow();
        printf("window hidden=1 own_foreground=%u foreground_unchanged=%u\n",
                final_foreground == hwnd, final_foreground == original_foreground);
        if (final_foreground == hwnd) outcome = 1;
        DestroyWindow(hwnd);
    }
    IDirect3D9_Release(d3d);
    return outcome;
}

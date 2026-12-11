/* SPDX-License-Identifier: MIT */
#define COBJMACROS
#define INITGUID
#include "windows-graphics-probe.h"
#include <d2d1.h>
#include <wincodec.h>

typedef HRESULT (WINAPI *imaging_factory_fn)(UINT, IWICImagingFactory **);
typedef HRESULT (WINAPI *d2d_factory_fn)(D2D1_FACTORY_TYPE, REFIID, const D2D1_FACTORY_OPTIONS *, void **);

static void require_success(HRESULT result, DWORD phase)
{
    if (FAILED(result)) ExitProcess((phase << 24) | ((DWORD)result & 0xffffff));
}

void start(void)
{
#ifdef EXECUTE_PROBE_SYSTEM_DXGI
    HMODULE warp=load_system_library(L"d3d10warp.dll");
    if (!warp) ExitProcess(0x0b000000|GetLastError());
    HMODULE dxgi=load_system_library(L"dxgi.dll");
    if (!dxgi) ExitProcess(0x0c000000|GetLastError());
#endif
    HMODULE codec=load_system_library(L"WindowsCodecs.dll"), d2d=load_system_library(L"d2d1.dll");
    if (!codec || !d2d) ExitProcess(0x01000000|GetLastError());
    imaging_factory_fn get_imaging=(void *)GetProcAddress(codec,"WICCreateImagingFactory_Proxy");
    d2d_factory_fn get_d2d=(void *)GetProcAddress(d2d,"D2D1CreateFactory");
    if (!get_imaging || !get_d2d) ExitProcess(2);

    IWICImagingFactory *imaging=NULL;
    require_success(get_imaging(WINCODEC_SDK_VERSION,&imaging),3);
    IWICBitmap *bitmap=NULL;
    require_success(IWICImagingFactory_CreateBitmap(imaging,2,1,&GUID_WICPixelFormat32bppPBGRA,
        WICBitmapCacheOnLoad,&bitmap),4);

    ID2D1Factory *factory=NULL;
    require_success(get_d2d(D2D1_FACTORY_TYPE_SINGLE_THREADED,&IID_ID2D1Factory,NULL,(void **)&factory),5);
    const D2D1_RENDER_TARGET_PROPERTIES properties={
        .type=D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        .pixelFormat={DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED},
        .dpiX=96.0f,.dpiY=96.0f,
    };
    ID2D1RenderTarget *target=NULL;
    require_success(ID2D1Factory_CreateWicBitmapRenderTarget(factory,bitmap,&properties,&target),6);
    const D2D1_COLOR_F red={1.0f,0.0f,0.0f,1.0f}, green={0.0f,1.0f,0.0f,1.0f};
    ID2D1SolidColorBrush *brush=NULL;
    require_success(ID2D1RenderTarget_CreateSolidColorBrush(target,&green,NULL,&brush),7);
    ID2D1RenderTarget_SetAntialiasMode(target,D2D1_ANTIALIAS_MODE_ALIASED);
    const D2D1_RECT_F right={1.0f,0.0f,2.0f,1.0f};
    ID2D1RenderTarget_BeginDraw(target);
    ID2D1RenderTarget_Clear(target,&red);
    ID2D1RenderTarget_FillRectangle(target,&right,(ID2D1Brush *)brush);
    require_success(ID2D1RenderTarget_EndDraw(target,NULL,NULL),8);
    BYTE pixels[8];
    const BYTE expected[]={0,0,255,255,0,255,0,255};
    require_success(IWICBitmap_CopyPixels(bitmap,NULL,8,sizeof(pixels),pixels),9);
    for (UINT i=0;i<sizeof(pixels);++i)
        if (pixels[i]!=expected[i]) ExitProcess(10);

    ID2D1SolidColorBrush_Release(brush);
    ID2D1RenderTarget_Release(target);
    ID2D1Factory_Release(factory);
    IWICBitmap_Release(bitmap);
    IWICImagingFactory_Release(imaging);
    FreeLibrary(d2d);
    FreeLibrary(codec);
#ifdef EXECUTE_PROBE_SYSTEM_DXGI
    FreeLibrary(dxgi);
    FreeLibrary(warp);
#endif
    ExitProcess(42);
}

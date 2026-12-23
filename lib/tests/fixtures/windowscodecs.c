/* SPDX-License-Identifier: MIT */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <wincodec.h>
#include "png-sample.h"

static IWICStream *memory(IWICImagingFactory *factory, const BYTE *data, DWORD length)
{
    IWICStream *stream;
    if (IWICImagingFactory_CreateStream(factory,&stream) ||
        IWICStream_InitializeFromMemory(stream,(BYTE *)data,length)) ExitProcess(2);
    return stream;
}

static void check_png(IWICImagingFactory *factory)
{
    IWICStream *stream = memory(factory,png,sizeof(png));
    IWICBitmapDecoder *decoder;
    IWICBitmapFrameDecode *frame;
    UINT count, w, h;
    GUID format;
    if (IWICImagingFactory_CreateDecoderFromStream(factory,(IStream *)stream,NULL,
        WICDecodeMetadataCacheOnLoad,&decoder)) ExitProcess(3);
    IWICStream_Release(stream);
    if (IWICBitmapDecoder_GetContainerFormat(decoder,&format) ||
        !IsEqualGUID(&format,&GUID_ContainerFormatPng) ||
        IWICBitmapDecoder_GetFrameCount(decoder,&count) || count != 1 ||
        SUCCEEDED(IWICBitmapDecoder_GetFrame(decoder,1,&frame)) ||
        IWICBitmapDecoder_GetFrame(decoder,0,&frame)) ExitProcess(4);
    IWICBitmapDecoder_Release(decoder);
    if (IWICBitmapFrameDecode_GetSize(frame,&w,&h) || w != 2 || h != 1) ExitProcess(5);

    IWICBitmapSource *bgra, *rgba;
    if (WICConvertBitmapSource(&GUID_WICPixelFormat32bppBGRA,(IWICBitmapSource *)frame,&bgra) ||
        WICConvertBitmapSource(&GUID_WICPixelFormat32bppRGBA,bgra,&rgba)) ExitProcess(6);
    IWICBitmapFrameDecode_Release(frame);
    DWORD argb[3] = {0,0,0xabcdef12};
    if (IWICBitmapSource_CopyPixels(bgra,NULL,12,8,(BYTE *)argb) ||
        argb[0] != 0xfff01044 || argb[1] != 0x8000ff00 || argb[2] != 0xabcdef12) ExitProcess(7);
    WICRect area = {1,0,1,1};
    if (IWICBitmapSource_CopyPixels(rgba,&area,4,4,(BYTE *)argb) || argb[0] != 0x8000ff00 ||
        IWICBitmapSource_CopyPixels(rgba,NULL,8,8,(BYTE *)argb) || argb[0] != 0xff4410f0) ExitProcess(8);
    area.X = INT_MAX;
    if (SUCCEEDED(IWICBitmapSource_CopyPixels(rgba,&area,8,8,(BYTE *)argb)) ||
        SUCCEEDED(IWICBitmapSource_CopyPixels(bgra,NULL,7,8,(BYTE *)argb)) ||
        SUCCEEDED(IWICBitmapSource_CopyPixels(rgba,NULL,8,7,(BYTE *)argb))) ExitProcess(9);

    IWICFormatConverter *converter;
    BOOL can;
    if (CoCreateInstance(&CLSID_WICDefaultFormatConverter,NULL,CLSCTX_INPROC_SERVER,
            &IID_IWICFormatConverter,(void **)&converter) ||
        IWICFormatConverter_CanConvert(converter,&GUID_WICPixelFormat32bppRGBA,&GUID_WICPixelFormat32bppPBGRA,&can) ||
        !can || IWICFormatConverter_Initialize(converter,rgba,&GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone,NULL,0,WICBitmapPaletteTypeCustom)) ExitProcess(10);
    IWICBitmapSource_Release(bgra);
    IWICBitmapSource_Release(rgba);
    if (IWICFormatConverter_CopyPixels(converter,NULL,8,8,(BYTE *)argb) ||
        argb[0] != 0xfff01044 || argb[1] != 0x80008000) ExitProcess(11);
    IWICFormatConverter_Release(converter);
}

static void check_bmp(IWICImagingFactory *factory)
{
    /* 1x2 bottom-up BGR with a one-byte pad in each row. */
    static const BYTE bmp[] = {
        'B','M',62,0,0,0,0,0,0,0,54,0,0,0,40,0,0,0,1,0,0,0,2,0,0,0,1,0,24,0,
        0,0,0,0,8,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,2,3,0,4,5,6,0
    };
    IWICStream *stream = memory(factory,bmp,sizeof(bmp));
    IWICBitmapDecoder *decoder;
    IWICBitmapFrameDecode *frame;
    DWORD caps;
    if (IWICImagingFactory_CreateDecoder(factory,&GUID_ContainerFormatBmp,NULL,&decoder) ||
        IWICBitmapDecoder_QueryCapability(decoder,(IStream *)stream,&caps) ||
        !(caps & WICBitmapDecoderCapabilityCanDecodeAllImages)) ExitProcess(12);
    IWICBitmapDecoder_Release(decoder);
    if (CoCreateInstance(&CLSID_WICBmpDecoder,NULL,CLSCTX_INPROC_SERVER,&IID_IWICBitmapDecoder,(void **)&decoder) ||
        IWICBitmapDecoder_Initialize(decoder,(IStream *)stream,WICDecodeMetadataCacheOnDemand) ||
        IWICBitmapDecoder_GetFrame(decoder,0,&frame)) ExitProcess(13);
    IWICStream_Release(stream);
    IWICBitmapDecoder_Release(decoder);
    IWICBitmapSource *rgb;
    if (WICConvertBitmapSource(&GUID_WICPixelFormat24bppRGB,(IWICBitmapSource *)frame,&rgb)) ExitProcess(14);
    IWICBitmapFrameDecode_Release(frame);
    BYTE pixels[8] = {0,0,0,255,0,0,0,254};
    if (IWICBitmapSource_CopyPixels(rgb,NULL,4,7,pixels) ||
        pixels[0] != 6 || pixels[1] != 5 || pixels[2] != 4 || pixels[3] != 255 ||
        pixels[4] != 3 || pixels[5] != 2 || pixels[6] != 1 || pixels[7] != 254 ||
        SUCCEEDED(IWICBitmapSource_CopyPixels(rgb,NULL,UINT_MAX,7,pixels))) ExitProcess(15);
    IWICBitmapSource_Release(rgb);

    stream = memory(factory,png,5);
    if (IWICImagingFactory_CreateDecoderFromStream(factory,(IStream *)stream,NULL,
        WICDecodeMetadataCacheOnDemand,&decoder) != WINCODEC_ERR_COMPONENTNOTFOUND || decoder) ExitProcess(16);
    IWICStream_Release(stream);
}

void start(void)
{
    IWICImagingFactory *factory;
    if (FAILED(CoInitializeEx(NULL,COINIT_MULTITHREADED)) ||
        CoCreateInstance(&CLSID_WICImagingFactory,NULL,CLSCTX_INPROC_SERVER,
            &IID_IWICImagingFactory,(void **)&factory)) ExitProcess(1);
    check_png(factory);
    check_bmp(factory);
    IWICImagingFactory_Release(factory);
    CoUninitialize();
    ExitProcess(42);
}

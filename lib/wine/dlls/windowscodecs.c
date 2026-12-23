/* SPDX-License-Identifier: MIT
 * Guest WIC entry points. The generated stream implementation is Wine's
 * windowscodecs/stream.c (LGPL-2.1-or-later). */
#define COBJMACROS
#define CONST_VTABLE
#define INITGUID
#include <windows.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <gdiplus.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define ERR(...) ((void)0)
#define FIXME(...) ((void)0)
HRESULT StreamImpl_Create(IWICStream **stream);
#include "wine-wic-stream.inc"

static HRESULT copy_rect(UINT width, UINT height, const WICRect *area, UINT bytes,
        UINT stride, UINT length, BYTE *dst, WICRect *rect)
{
    if (!dst || width > INT_MAX || height > INT_MAX) return E_INVALIDARG;
    *rect = area ? *area : (WICRect){0,0,width,height};
    if (rect->X < 0 || rect->Y < 0 || rect->Width <= 0 || rect->Height <= 0 ||
        (UINT)rect->X + rect->Width > width || (UINT)rect->Y + rect->Height > height)
        return E_INVALIDARG;
    UINT64 row = (UINT64)rect->Width * bytes;
    if (row > stride) return E_INVALIDARG;
    if ((UINT64)(rect->Height - 1) * stride + row > length) return WINCODEC_ERR_INSUFFICIENTBUFFER;
    return S_OK;
}

static HRESULT no_result(void **out, HRESULT hr)
{
    if (!out) return E_INVALIDARG;
    *out = NULL;
    return hr;
}

#include "wic-decoder.h"
#include "wic-converter.h"

static ULONG WINAPI imaging_addref(IWICImagingFactory *iface) { return 2; }
static ULONG WINAPI imaging_release(IWICImagingFactory *iface) { return 1; }

static HRESULT WINAPI imaging_query(IWICImagingFactory *iface, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualIID(iid,&IID_IUnknown) && !IsEqualIID(iid,&IID_IWICImagingFactory)) return E_NOINTERFACE;
    imaging_addref(iface);
    *out = iface;
    return S_OK;
}

static HRESULT WINAPI imaging_decoder(IWICImagingFactory *iface, REFGUID format,
        const GUID *vendor, IWICBitmapDecoder **out)
{
    if (!format || !out) return E_INVALIDARG;
    if (IsEqualGUID(format,&GUID_ContainerFormatPng)) return new_decoder(&GUID_ContainerFormatPng,out);
    if (IsEqualGUID(format,&GUID_ContainerFormatBmp)) return new_decoder(&GUID_ContainerFormatBmp,out);
    return no_result((void **)out,WINCODEC_ERR_COMPONENTNOTFOUND);
}

static HRESULT WINAPI imaging_stream_decoder(IWICImagingFactory *iface, IStream *stream,
        const GUID *vendor, WICDecodeOptions options, IWICBitmapDecoder **out)
{
    if (!out) return E_INVALIDARG;
    *out = NULL;
    IWICBitmapDecoder *decoder;
    HRESULT hr = new_decoder(NULL,&decoder);
    if (FAILED(hr)) return hr;
    hr = decoder_initialize(decoder,stream,options);
    if (FAILED(hr)) decoder_release(decoder);
    else *out = decoder;
    return hr;
}

static HRESULT WINAPI imaging_file_decoder(IWICImagingFactory *iface, LPCWSTR name,
        const GUID *vendor, DWORD access, WICDecodeOptions options, IWICBitmapDecoder **out)
{
    if (!out) return E_INVALIDARG;
    *out = NULL;
    if (!name) return E_INVALIDARG;
    IWICStream *stream;
    HRESULT hr = StreamImpl_Create(&stream);
    if (FAILED(hr)) return hr;
    hr = IWICStream_InitializeFromFilename(stream,name,access);
    if (SUCCEEDED(hr)) hr = imaging_stream_decoder(iface,(IStream *)stream,vendor,options,out);
    IWICStream_Release(stream);
    return hr;
}

static HRESULT WINAPI imaging_handle_decoder(IWICImagingFactory *iface, ULONG_PTR handle,
        const GUID *vendor, WICDecodeOptions options, IWICBitmapDecoder **out)
{
    if (!out) return E_INVALIDARG;
    *out = NULL;
    IWICStream *stream;
    HRESULT hr = StreamImpl_Create(&stream);
    if (FAILED(hr)) return hr;
    hr = stream_initialize_from_filehandle(stream,(HANDLE)handle);
    if (SUCCEEDED(hr)) hr = imaging_stream_decoder(iface,(IStream *)stream,vendor,options,out);
    IWICStream_Release(stream);
    return hr;
}

static HRESULT WINAPI imaging_converter(IWICImagingFactory *iface, IWICFormatConverter **out)
{
    return new_converter(out);
}

static HRESULT WINAPI imaging_stream(IWICImagingFactory *iface, IWICStream **out)
{
    return StreamImpl_Create(out);
}

/* Unsupported factory operations must leave a well-defined interface pointer. */
#define UNSUPPORTED(method, ...) \
    static HRESULT WINAPI imaging_##method(IWICImagingFactory *iface, __VA_ARGS__) \
    { return no_result((void **)out,E_NOTIMPL); }

UNSUPPORTED(component, REFCLSID clsid, IWICComponentInfo **out)
UNSUPPORTED(encoder, REFGUID format, const GUID *vendor, IWICBitmapEncoder **out)
UNSUPPORTED(palette, IWICPalette **out)
UNSUPPORTED(scaler, IWICBitmapScaler **out)
UNSUPPORTED(clipper, IWICBitmapClipper **out)
UNSUPPORTED(rotator, IWICBitmapFlipRotator **out)
UNSUPPORTED(color_context, IWICColorContext **out)
UNSUPPORTED(color_transform, IWICColorTransform **out)
UNSUPPORTED(bitmap, UINT width, UINT height, REFWICPixelFormatGUID format,
    WICBitmapCreateCacheOption option, IWICBitmap **out)
UNSUPPORTED(from_source, IWICBitmapSource *source, WICBitmapCreateCacheOption option, IWICBitmap **out)
UNSUPPORTED(from_rect, IWICBitmapSource *source, UINT x, UINT y, UINT width, UINT height, IWICBitmap **out)
UNSUPPORTED(from_memory, UINT width, UINT height, REFWICPixelFormatGUID format,
    UINT stride, UINT length, BYTE *buffer, IWICBitmap **out)
UNSUPPORTED(from_bitmap, HBITMAP bitmap, HPALETTE palette, WICBitmapAlphaChannelOption option, IWICBitmap **out)
UNSUPPORTED(from_icon, HICON icon, IWICBitmap **out)
UNSUPPORTED(enumerator, DWORD types, DWORD options, IEnumUnknown **out)
UNSUPPORTED(encode_decoder, IWICBitmapDecoder *decoder, IWICFastMetadataEncoder **out)
UNSUPPORTED(encode_frame, IWICBitmapFrameDecode *frame, IWICFastMetadataEncoder **out)
UNSUPPORTED(query_writer, REFGUID format, const GUID *vendor, IWICMetadataQueryWriter **out)
UNSUPPORTED(from_reader, IWICMetadataQueryReader *reader, const GUID *vendor, IWICMetadataQueryWriter **out)
#undef UNSUPPORTED

static const IWICImagingFactoryVtbl imaging_vtbl = {
    imaging_query, imaging_addref, imaging_release, imaging_file_decoder, imaging_stream_decoder,
    imaging_handle_decoder, imaging_component, imaging_decoder, imaging_encoder, imaging_palette,
    imaging_converter, imaging_scaler, imaging_clipper, imaging_rotator, imaging_stream,
    imaging_color_context, imaging_color_transform, imaging_bitmap, imaging_from_source,
    imaging_from_rect, imaging_from_memory, imaging_from_bitmap, imaging_from_icon,
    imaging_enumerator, imaging_encode_decoder, imaging_encode_frame, imaging_query_writer, imaging_from_reader
};

static IWICImagingFactory imaging = {&imaging_vtbl};

HRESULT WINAPI WICCreateImagingFactory_Proxy(UINT version, IWICImagingFactory **out)
{
    return imaging_query(&imaging,&IID_IWICImagingFactory,(void **)out);
}

struct class_factory {
    IClassFactory iface;
    const CLSID *id;
    const GUID *container;
};

static ULONG WINAPI class_addref(IClassFactory *iface) { return 2; }
static ULONG WINAPI class_release(IClassFactory *iface) { return 1; }

static HRESULT WINAPI class_query(IClassFactory *iface, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualIID(iid,&IID_IUnknown) && !IsEqualIID(iid,&IID_IClassFactory)) return E_NOINTERFACE;
    class_addref(iface);
    *out = iface;
    return S_OK;
}

static HRESULT WINAPI class_create(IClassFactory *iface, IUnknown *outer, REFIID iid, void **out)
{
    struct class_factory *factory = CONTAINING_RECORD(iface,struct class_factory,iface);
    if (!out) return E_POINTER;
    *out = NULL;
    if (outer) return CLASS_E_NOAGGREGATION;
    if (factory->container) {
        IWICBitmapDecoder *decoder;
        HRESULT hr = new_decoder(factory->container,&decoder);
        if (FAILED(hr)) return hr;
        hr = decoder_query(decoder,iid,out);
        decoder_release(decoder);
        return hr;
    }
    if (factory->id == &CLSID_WICDefaultFormatConverter) {
        IWICFormatConverter *converter;
        HRESULT hr = new_converter(&converter);
        if (FAILED(hr)) return hr;
        hr = converter_query(converter,iid,out);
        converter_release(converter);
        return hr;
    }
    return imaging_query(&imaging,iid,out);
}

static HRESULT WINAPI class_lock(IClassFactory *iface, BOOL lock) { return S_OK; }

static const IClassFactoryVtbl class_vtbl = {
    class_query, class_addref, class_release, class_create, class_lock
};

HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID iid, void **out)
{
    static struct class_factory classes[] = {
        {{&class_vtbl}, &CLSID_WICImagingFactory, NULL},
        {{&class_vtbl}, &CLSID_WICDefaultFormatConverter, NULL},
        {{&class_vtbl}, &CLSID_WICPngDecoder, &GUID_ContainerFormatPng},
        {{&class_vtbl}, &CLSID_WICBmpDecoder, &GUID_ContainerFormatBmp}
    };
    if (!out) return E_POINTER;
    *out = NULL;
    for (UINT i = 0; i < ARRAYSIZE(classes); ++i)
        if (IsEqualCLSID(clsid,classes[i].id)) return class_query(&classes[i].iface,iid,out);
    return CLASS_E_CLASSNOTAVAILABLE;
}

HRESULT WINAPI DllCanUnloadNow(void) { return S_FALSE; }

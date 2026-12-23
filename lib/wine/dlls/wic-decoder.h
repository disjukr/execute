/* SPDX-License-Identifier: MIT
 * Keep one read-only lock on the decoded image. A frame may outlive its
 * decoder interface, and the original IStream must stay alive with both. */
struct decoder {
    IWICBitmapDecoder iface;
    IWICBitmapFrameDecode frame;
    LONG refs;
    const GUID *container;
    IStream *stream;
    GpImage *image;
    BitmapData pixels;
    REAL dpi_x, dpi_y;
};

static struct decoder *from_decoder(IWICBitmapDecoder *iface)
{
    return CONTAINING_RECORD(iface,struct decoder,iface);
}

static struct decoder *from_frame(IWICBitmapFrameDecode *iface)
{
    return CONTAINING_RECORD(iface,struct decoder,frame);
}

static ULONG WINAPI decoder_addref(IWICBitmapDecoder *iface)
{
    return InterlockedIncrement(&from_decoder(iface)->refs);
}

static ULONG WINAPI decoder_release(IWICBitmapDecoder *iface)
{
    struct decoder *d = from_decoder(iface);
    LONG refs = InterlockedDecrement(&d->refs);
    if (!refs) {
        if (d->image) {
            GdipBitmapUnlockBits((GpBitmap *)d->image,&d->pixels);
            GdipDisposeImage(d->image);
            IStream_Release(d->stream);
        }
        free(d);
    }
    return refs;
}

static HRESULT WINAPI decoder_query(IWICBitmapDecoder *iface, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualIID(iid,&IID_IUnknown) && !IsEqualIID(iid,&IID_IWICBitmapDecoder)) return E_NOINTERFACE;
    decoder_addref(iface);
    *out = iface;
    return S_OK;
}

static HRESULT detect_container(IStream *stream, const GUID **container)
{
    static const BYTE png[] = {137,80,78,71,13,10,26,10};
    BYTE bytes[sizeof(png)];
    ULONG count = 0;
    ULARGE_INTEGER pos;
    LARGE_INTEGER offset = {0};
    if (!stream) return E_INVALIDARG;
    HRESULT hr = IStream_Seek(stream,offset,STREAM_SEEK_CUR,&pos);
    if (FAILED(hr)) return hr;
    hr = IStream_Seek(stream,offset,STREAM_SEEK_SET,NULL);
    if (FAILED(hr)) return hr;
    hr = IStream_Read(stream,bytes,sizeof(bytes),&count);
    offset.QuadPart = pos.QuadPart;
    HRESULT restore = IStream_Seek(stream,offset,STREAM_SEEK_SET,NULL);
    if (FAILED(hr)) return hr;
    if (FAILED(restore)) return restore;
    if (count == sizeof(png) && !memcmp(bytes,png,sizeof(png))) *container = &GUID_ContainerFormatPng;
    else if (count >= 2 && bytes[0] == 'B' && bytes[1] == 'M') *container = &GUID_ContainerFormatBmp;
    else return WINCODEC_ERR_COMPONENTNOTFOUND;
    return S_OK;
}

static HRESULT WINAPI decoder_capability(IWICBitmapDecoder *iface, IStream *stream, DWORD *caps)
{
    const GUID *container;
    if (!caps) return E_INVALIDARG;
    *caps = 0;
    HRESULT hr = detect_container(stream,&container);
    if (FAILED(hr)) return hr;
    if (IsEqualGUID(container,from_decoder(iface)->container))
        *caps = WICBitmapDecoderCapabilityCanDecodeAllImages | WICBitmapDecoderCapabilityCanDecodeSomeImages;
    return S_OK;
}

static HRESULT WINAPI decoder_initialize(IWICBitmapDecoder *iface, IStream *stream, WICDecodeOptions options)
{
    struct decoder *d = from_decoder(iface);
    const GUID *format;
    if (d->image) return WINCODEC_ERR_WRONGSTATE;
    HRESULT hr = detect_container(stream,&format);
    if (FAILED(hr)) return hr;
    if (d->container && !IsEqualGUID(format,d->container)) return WINCODEC_ERR_BADIMAGE;
    GpImage *image = NULL;
    GpStatus status = GdipLoadImageFromStream(stream,&image);
    if (status != Ok) return status == OutOfMemory ? E_OUTOFMEMORY : WINCODEC_ERR_BADIMAGE;
    UINT width, height;
    if (GdipGetImageWidth(image,&width) != Ok || GdipGetImageHeight(image,&height) != Ok ||
        !width || !height || width > INT_MAX || height > INT_MAX) {
        GdipDisposeImage(image);
        return WINCODEC_ERR_BADIMAGE;
    }
    GdipGetImageHorizontalResolution(image,&d->dpi_x);
    GdipGetImageVerticalResolution(image,&d->dpi_y);
    GpRect rect = {0,0,width,height};
    status = GdipBitmapLockBits((GpBitmap *)image,&rect,ImageLockModeRead,PixelFormat32bppARGB,&d->pixels);
    if (status != Ok) {
        GdipDisposeImage(image);
        return status == OutOfMemory ? E_OUTOFMEMORY : WINCODEC_ERR_BADIMAGE;
    }
    IStream_AddRef(stream);
    d->container = format;
    d->stream = stream;
    d->image = image;
    return S_OK;
}

static HRESULT WINAPI decoder_format(IWICBitmapDecoder *iface, GUID *format)
{
    if (!format) return E_INVALIDARG;
    *format = *from_decoder(iface)->container;
    return S_OK;
}

static HRESULT WINAPI decoder_info(IWICBitmapDecoder *iface, IWICBitmapDecoderInfo **info)
{
    return no_result((void **)info,E_NOTIMPL);
}

static HRESULT WINAPI decoder_palette(IWICBitmapDecoder *iface, IWICPalette *palette)
{
    return WINCODEC_ERR_PALETTEUNAVAILABLE;
}

static HRESULT WINAPI decoder_metadata(IWICBitmapDecoder *iface, IWICMetadataQueryReader **reader)
{
    return no_result((void **)reader,WINCODEC_ERR_UNSUPPORTEDOPERATION);
}

static HRESULT WINAPI decoder_preview(IWICBitmapDecoder *iface, IWICBitmapSource **out)
{
    return no_result((void **)out,WINCODEC_ERR_UNSUPPORTEDOPERATION);
}

static HRESULT WINAPI decoder_colors(IWICBitmapDecoder *iface, UINT count, IWICColorContext **colors, UINT *actual)
{
    if (!actual) return E_INVALIDARG;
    *actual = 0;
    return WINCODEC_ERR_UNSUPPORTEDOPERATION;
}

static HRESULT WINAPI decoder_thumbnail(IWICBitmapDecoder *iface, IWICBitmapSource **out)
{
    return no_result((void **)out,WINCODEC_ERR_CODECNOTHUMBNAIL);
}

static HRESULT WINAPI decoder_count(IWICBitmapDecoder *iface, UINT *count)
{
    if (!count) return E_INVALIDARG;
    *count = from_decoder(iface)->image ? 1 : 0;
    return S_OK;
}

static HRESULT WINAPI decoder_frame(IWICBitmapDecoder *iface, UINT index, IWICBitmapFrameDecode **out)
{
    if (!out) return E_INVALIDARG;
    *out = NULL;
    struct decoder *d = from_decoder(iface);
    if (!d->image) return WINCODEC_ERR_FRAMEMISSING;
    if (index) return E_INVALIDARG;
    decoder_addref(iface);
    *out = &d->frame;
    return S_OK;
}

static const IWICBitmapDecoderVtbl decoder_vtbl = {
    decoder_query, decoder_addref, decoder_release, decoder_capability, decoder_initialize,
    decoder_format, decoder_info, decoder_palette, decoder_metadata, decoder_preview,
    decoder_colors, decoder_thumbnail, decoder_count, decoder_frame
};

static ULONG WINAPI frame_addref(IWICBitmapFrameDecode *iface)
{
    return decoder_addref(&from_frame(iface)->iface);
}

static ULONG WINAPI frame_release(IWICBitmapFrameDecode *iface)
{
    return decoder_release(&from_frame(iface)->iface);
}

static HRESULT WINAPI frame_query(IWICBitmapFrameDecode *iface, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualIID(iid,&IID_IUnknown) && !IsEqualIID(iid,&IID_IWICBitmapSource) &&
        !IsEqualIID(iid,&IID_IWICBitmapFrameDecode)) return E_NOINTERFACE;
    frame_addref(iface);
    *out = iface;
    return S_OK;
}

static HRESULT WINAPI frame_size(IWICBitmapFrameDecode *iface, UINT *width, UINT *height)
{
    const BitmapData *p = &from_frame(iface)->pixels;
    if (!width || !height) return E_INVALIDARG;
    *width = p->Width;
    *height = p->Height;
    return S_OK;
}

static HRESULT WINAPI frame_format(IWICBitmapFrameDecode *iface, WICPixelFormatGUID *format)
{
    if (!format) return E_INVALIDARG;
    *format = GUID_WICPixelFormat32bppBGRA;
    return S_OK;
}

static HRESULT WINAPI frame_resolution(IWICBitmapFrameDecode *iface, double *x, double *y)
{
    struct decoder *d = from_frame(iface);
    if (!x || !y) return E_INVALIDARG;
    *x = d->dpi_x > 0 ? d->dpi_x : 96;
    *y = d->dpi_y > 0 ? d->dpi_y : 96;
    return S_OK;
}

static HRESULT WINAPI frame_palette(IWICBitmapFrameDecode *iface, IWICPalette *palette)
{
    return WINCODEC_ERR_PALETTEUNAVAILABLE;
}

static HRESULT WINAPI frame_copy(IWICBitmapFrameDecode *iface, const WICRect *area,
        UINT stride, UINT length, BYTE *dst)
{
    const BitmapData *p = &from_frame(iface)->pixels;
    WICRect rect;
    HRESULT hr = copy_rect(p->Width,p->Height,area,4,stride,length,dst,&rect);
    if (FAILED(hr)) return hr;
    for (int y = 0; y < rect.Height; ++y)
        memcpy(dst + (SIZE_T)y * stride, (BYTE *)p->Scan0 + (INT_PTR)(y + rect.Y) * p->Stride +
            (SIZE_T)rect.X * 4, (SIZE_T)rect.Width * 4);
    return S_OK;
}

static HRESULT WINAPI frame_metadata(IWICBitmapFrameDecode *iface, IWICMetadataQueryReader **reader)
{
    return no_result((void **)reader,WINCODEC_ERR_UNSUPPORTEDOPERATION);
}

static HRESULT WINAPI frame_colors(IWICBitmapFrameDecode *iface, UINT count, IWICColorContext **colors, UINT *actual)
{
    return decoder_colors(&from_frame(iface)->iface,count,colors,actual);
}

static HRESULT WINAPI frame_thumbnail(IWICBitmapFrameDecode *iface, IWICBitmapSource **out)
{
    return no_result((void **)out,WINCODEC_ERR_CODECNOTHUMBNAIL);
}

static const IWICBitmapFrameDecodeVtbl frame_vtbl = {
    frame_query, frame_addref, frame_release, frame_size, frame_format, frame_resolution,
    frame_palette, frame_copy, frame_metadata, frame_colors, frame_thumbnail
};

static HRESULT new_decoder(const GUID *container, IWICBitmapDecoder **out)
{
    if (!out) return E_INVALIDARG;
    *out = NULL;
    struct decoder *d = calloc(1,sizeof(*d));
    if (!d) return E_OUTOFMEMORY;
    d->iface.lpVtbl = &decoder_vtbl;
    d->frame.lpVtbl = &frame_vtbl;
    d->refs = 1;
    d->container = container;
    *out = &d->iface;
    return S_OK;
}

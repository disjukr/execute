/* SPDX-License-Identifier: MIT */
struct pixel_format {
    const GUID *id;
    BYTE bytes, red, blue;
    BOOL alpha, premultiplied;
};

static const struct pixel_format *pixel_format(REFGUID id)
{
    static const struct pixel_format formats[] = {
        {&GUID_WICPixelFormat32bppBGRA,  4,2,0,TRUE,FALSE},
        {&GUID_WICPixelFormat32bppPBGRA, 4,2,0,TRUE,TRUE},
        {&GUID_WICPixelFormat32bppRGBA,  4,0,2,TRUE,FALSE},
        {&GUID_WICPixelFormat32bppPRGBA, 4,0,2,TRUE,TRUE},
        {&GUID_WICPixelFormat32bppBGR,   4,2,0,FALSE,FALSE},
        {&GUID_WICPixelFormat32bppRGB,   4,0,2,FALSE,FALSE},
        {&GUID_WICPixelFormat24bppBGR,   3,2,0,FALSE,FALSE},
        {&GUID_WICPixelFormat24bppRGB,   3,0,2,FALSE,FALSE}
    };
    for (UINT i = 0; i < ARRAYSIZE(formats); ++i)
        if (IsEqualGUID(id,formats[i].id)) return &formats[i];
    return NULL;
}

struct converter {
    IWICFormatConverter iface;
    LONG refs;
    IWICBitmapSource *source;
    const struct pixel_format *input, *output;
};

static struct converter *from_converter(IWICFormatConverter *iface)
{
    return CONTAINING_RECORD(iface,struct converter,iface);
}

static ULONG WINAPI converter_addref(IWICFormatConverter *iface)
{
    return InterlockedIncrement(&from_converter(iface)->refs);
}

static ULONG WINAPI converter_release(IWICFormatConverter *iface)
{
    struct converter *c = from_converter(iface);
    LONG refs = InterlockedDecrement(&c->refs);
    if (!refs) {
        if (c->source) IWICBitmapSource_Release(c->source);
        free(c);
    }
    return refs;
}

static HRESULT WINAPI converter_query(IWICFormatConverter *iface, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualIID(iid,&IID_IUnknown) && !IsEqualIID(iid,&IID_IWICBitmapSource) &&
        !IsEqualIID(iid,&IID_IWICFormatConverter)) return E_NOINTERFACE;
    converter_addref(iface);
    *out = iface;
    return S_OK;
}

static HRESULT WINAPI converter_size(IWICFormatConverter *iface, UINT *width, UINT *height)
{
    struct converter *c = from_converter(iface);
    if (!c->source) return WINCODEC_ERR_WRONGSTATE;
    return IWICBitmapSource_GetSize(c->source,width,height);
}

static HRESULT WINAPI converter_format(IWICFormatConverter *iface, WICPixelFormatGUID *format)
{
    struct converter *c = from_converter(iface);
    if (!format) return E_INVALIDARG;
    if (!c->source) return WINCODEC_ERR_WRONGSTATE;
    *format = *c->output->id;
    return S_OK;
}

static HRESULT WINAPI converter_resolution(IWICFormatConverter *iface, double *x, double *y)
{
    struct converter *c = from_converter(iface);
    if (!c->source) return WINCODEC_ERR_WRONGSTATE;
    return IWICBitmapSource_GetResolution(c->source,x,y);
}

static HRESULT WINAPI converter_palette(IWICFormatConverter *iface, IWICPalette *palette)
{
    return WINCODEC_ERR_PALETTEUNAVAILABLE;
}

static BYTE straight(BYTE value, BYTE alpha)
{
    return value >= alpha ? 255 : value * 255 / alpha;
}

static void convert_row(const struct pixel_format *in, const struct pixel_format *out,
        const BYTE *src, BYTE *dst, UINT width)
{
    for (UINT x = 0; x < width; ++x, src += in->bytes, dst += out->bytes) {
        BYTE r = src[in->red], g = src[1], b = src[in->blue], a = in->alpha ? src[3] : 255;
        if (in->premultiplied != out->premultiplied && a != 255) {
            if (out->premultiplied) {
                r = (r * a + 127) / 255;
                g = (g * a + 127) / 255;
                b = (b * a + 127) / 255;
            } else if (a) {
                r = straight(r,a);
                g = straight(g,a);
                b = straight(b,a);
            }
        }
        dst[out->red] = r;
        dst[1] = g;
        dst[out->blue] = b;
        if (out->bytes == 4) dst[3] = out->alpha ? a : 255;
    }
}

static HRESULT WINAPI converter_copy(IWICFormatConverter *iface, const WICRect *area,
        UINT stride, UINT length, BYTE *dst)
{
    struct converter *c = from_converter(iface);
    WICRect rect;
    UINT width, height;
    HRESULT hr = converter_size(iface,&width,&height);
    if (FAILED(hr)) return hr;
    hr = copy_rect(width,height,area,c->output->bytes,stride,length,dst,&rect);
    if (FAILED(hr)) return hr;

    /* The common 32-bit conversion can use one CopyPixels and work in place.
     * A different pixel width needs only one input scanline of scratch. */
    if (c->input->bytes == c->output->bytes) {
        hr = IWICBitmapSource_CopyPixels(c->source,area,stride,length,dst);
        if (FAILED(hr) || c->input == c->output) return hr;
        for (int y = 0; y < rect.Height; ++y) {
            BYTE *row = dst + (SIZE_T)y * stride;
            convert_row(c->input,c->output,row,row,rect.Width);
        }
        return S_OK;
    }
    if ((UINT)rect.Width > UINT_MAX / c->input->bytes) return E_INVALIDARG;
    UINT size = rect.Width * (UINT)c->input->bytes;
    BYTE *tmp = malloc(size);
    if (!tmp) return E_OUTOFMEMORY;
    WICRect row = {rect.X,rect.Y,rect.Width,1};
    for (int y = 0; y < rect.Height; ++y, ++row.Y) {
        hr = IWICBitmapSource_CopyPixels(c->source,&row,size,size,tmp);
        if (FAILED(hr)) break;
        convert_row(c->input,c->output,tmp,dst + (SIZE_T)y * stride,rect.Width);
    }
    free(tmp);
    return hr;
}

static HRESULT WINAPI converter_init(IWICFormatConverter *iface, IWICBitmapSource *source,
        REFWICPixelFormatGUID dst, WICBitmapDitherType dither, IWICPalette *palette,
        double threshold, WICBitmapPaletteType translate)
{
    struct converter *c = from_converter(iface);
    if (!source || !dst || (void *)source == (void *)iface) return E_INVALIDARG;
    if (c->source) return WINCODEC_ERR_WRONGSTATE;
    WICPixelFormatGUID src;
    HRESULT hr = IWICBitmapSource_GetPixelFormat(source,&src);
    if (FAILED(hr)) return hr;
    const struct pixel_format *in = pixel_format(&src), *out = pixel_format(dst);
    if (!in || !out) return WINCODEC_ERR_UNSUPPORTEDPIXELFORMAT;
    IWICBitmapSource_AddRef(source);
    c->input = in;
    c->output = out;
    c->source = source;
    return S_OK;
}

static HRESULT WINAPI converter_can_convert(IWICFormatConverter *iface,
        REFWICPixelFormatGUID src, REFWICPixelFormatGUID dst, BOOL *can)
{
    if (!src || !dst || !can) return E_INVALIDARG;
    *can = pixel_format(src) && pixel_format(dst);
    return S_OK;
}

static const IWICFormatConverterVtbl converter_vtbl = {
    converter_query, converter_addref, converter_release, converter_size, converter_format,
    converter_resolution, converter_palette, converter_copy, converter_init, converter_can_convert
};

static HRESULT new_converter(IWICFormatConverter **out)
{
    if (!out) return E_INVALIDARG;
    *out = NULL;
    struct converter *c = calloc(1,sizeof(*c));
    if (!c) return E_OUTOFMEMORY;
    c->iface.lpVtbl = &converter_vtbl;
    c->refs = 1;
    *out = &c->iface;
    return S_OK;
}

HRESULT WINAPI WICConvertBitmapSource(REFWICPixelFormatGUID dst, IWICBitmapSource *source, IWICBitmapSource **out)
{
    WICPixelFormatGUID src;
    if (!out) return E_INVALIDARG;
    *out = NULL;
    if (!source || !dst) return E_INVALIDARG;
    HRESULT hr = IWICBitmapSource_GetPixelFormat(source,&src);
    if (FAILED(hr)) return hr;
    if (IsEqualGUID(&src,dst)) {
        IWICBitmapSource_AddRef(source);
        *out = source;
        return S_OK;
    }
    IWICFormatConverter *converter;
    hr = new_converter(&converter);
    if (FAILED(hr)) return hr;
    hr = converter_init(converter,source,dst,WICBitmapDitherTypeNone,NULL,0,WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(hr)) *out = (IWICBitmapSource *)converter;
    else converter_release(converter);
    return hr;
}

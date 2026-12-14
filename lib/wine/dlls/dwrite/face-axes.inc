/* The Wine face constructor currently realizes the default instance. Use
 * its OpenType resource so both fvar and static axes have the same order. */
static UINT32 WINAPI dwritefontface5_GetFontAxisValueCount(IDWriteFontFace5 *iface)
{
    IDWriteFontResource *resource;
    if (FAILED(IDWriteFontFace5_GetFontResource(iface, &resource))) return 0;
    UINT32 count = IDWriteFontResource_GetFontAxisCount(resource);
    IDWriteFontResource_Release(resource);
    return count;
}

static HRESULT WINAPI dwritefontface5_GetFontAxisValues(IDWriteFontFace5 *iface,
        DWRITE_FONT_AXIS_VALUE *values, UINT32 count)
{
    IDWriteFontResource *resource;
    HRESULT hr;
    if (count && !values) return E_INVALIDARG;
    if (FAILED(hr = IDWriteFontFace5_GetFontResource(iface, &resource))) return hr;
    hr = IDWriteFontResource_GetDefaultFontAxisValues(resource, values, count);
    IDWriteFontResource_Release(resource);
    return hr;
}


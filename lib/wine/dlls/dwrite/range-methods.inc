static HRESULT WINAPI dwritetextlayout4_SetFontAxisValues(IDWriteTextLayout4 *iface,
        const DWRITE_FONT_AXIS_VALUE *axes, UINT32 count, DWRITE_TEXT_RANGE range)
{
    struct dwrite_textlayout *layout = impl_from_IDWriteTextLayout4(iface);
    struct layout_range_attr_value value = {0};
    struct face_selection check = {0};
    HRESULT hr;
    if (FAILED(hr = select_axes(&check, axes, count))) return hr;
    value.range = range;
    if (count && !(value.u.axes = copy_axes(axes, count))) return E_OUTOFMEMORY;
    hr = set_layout_range_attr(layout, LAYOUT_RANGE_ATTR_AXES, &value);
    release_axes(value.u.axes);
    return hr;
}

static UINT32 WINAPI dwritetextlayout4_GetFontAxisValueCount(IDWriteTextLayout4 *iface, UINT32 pos)
{
    struct layout_range *range = get_layout_range_by_pos(impl_from_IDWriteTextLayout4(iface), pos);
    return range->axes ? range->axes->count : 0;
}

static HRESULT WINAPI dwritetextlayout4_GetFontAxisValues(IDWriteTextLayout4 *iface, UINT32 pos,
        DWRITE_FONT_AXIS_VALUE *values, UINT32 count, DWRITE_TEXT_RANGE *out)
{
    struct layout_range *range = get_layout_range_by_pos(impl_from_IDWriteTextLayout4(iface), pos);
    if (range->axes)
    {
        if (count < range->axes->count) return E_NOT_SUFFICIENT_BUFFER;
        if (!values) return E_INVALIDARG;
        memcpy(values, range->axes->values, range->axes->count * sizeof(*values));
    }
    return return_range(&range->h, out);
}


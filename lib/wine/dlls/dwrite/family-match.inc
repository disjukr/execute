    struct face_selection axes = {DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL};
    IDWriteFontList *list;
    HRESULT hr;

    if (!fontlist) return E_INVALIDARG;
    *fontlist = NULL;
    if (FAILED(hr = select_axes(&axes, axis_values, num_values))) return hr;
    hr = dwritefontfamily_GetMatchingFonts(iface, axes.weight, axes.width, axes.style, &list);
    if (SUCCEEDED(hr))
    {
        hr = IDWriteFontList_QueryInterface(list, &IID_IDWriteFontList2, (void **)fontlist);
        IDWriteFontList_Release(list);
    }
    return hr;

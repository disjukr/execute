    struct face_selection axes = {DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL};
    IDWriteFont *font;
    IDWriteFontFace *face;
    HRESULT hr;
    if (!ret_fontface || !mapped_length || !scale) return E_INVALIDARG;
    *ret_fontface = NULL;
    if (FAILED(hr = select_axes(&axes, axis_values, values_count))) return hr;
    hr = fontfallback_MapCharacters(iface, source, position, length, basecollection,
            basefamily, axes.weight, axes.style, axes.width, mapped_length, &font, scale);
    if (FAILED(hr) || !font) return hr;
    hr = IDWriteFont_CreateFontFace(font, &face);
    IDWriteFont_Release(font);
    if (FAILED(hr)) return hr;
    hr = IDWriteFontFace_QueryInterface(face, &IID_IDWriteFontFace5, (void **)ret_fontface);
    IDWriteFontFace_Release(face);
    return hr;

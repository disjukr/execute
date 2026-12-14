    IDWriteFontFaceReference1 *reference;
    HRESULT hr;
    if (!fontface) return E_INVALIDARG;
    *fontface = NULL;
    if (FAILED(hr = dwritefontset1_GetFontFaceReference(iface, index, &reference))) return hr;
    hr = fontfacereference1_CreateFontFace(reference, fontface);
    IDWriteFontFaceReference1_Release(reference);
    return hr;

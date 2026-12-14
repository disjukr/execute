    IDWriteFontFamily2 *family;
    UINT32 index;
    BOOL exists;
    HRESULT hr;

    if (!fontlist || !familyname) return E_INVALIDARG;
    *fontlist = NULL;
    if (FAILED(hr = dwritefontcollection_FindFamilyName(iface, familyname, &index, &exists))) return hr;
    if (!exists) return DWRITE_E_NOFONT;
    if (FAILED(hr = dwritefontcollection2_GetFontFamily(iface, index, &family))) return hr;
    hr = dwritefontfamily2_GetMatchingFonts(family, axis_values, num_values, fontlist);
    IDWriteFontFamily2_Release(family);
    return hr;

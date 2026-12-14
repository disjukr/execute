static HRESULT WINAPI dwritefontset_FindFontFaceReference(IDWriteFontSet3 *iface,
        IDWriteFontFaceReference *reference, UINT32 *index, BOOL *exists)
{
    struct dwrite_fontset *set = impl_from_IDWriteFontSet3(iface);
    IDWriteFontFile *file;
    HRESULT hr;

    if (!reference || !index || !exists) return E_INVALIDARG;
    *index = ~0u;
    *exists = FALSE;
    if (FAILED(hr = IDWriteFontFaceReference_GetFontFile(reference, &file))) return hr;
    UINT32 face = IDWriteFontFaceReference_GetFontFaceIndex(reference);
    DWRITE_FONT_SIMULATIONS simulations = IDWriteFontFaceReference_GetSimulations(reference);
    for (UINT32 i = 0; i < set->count; ++i)
    {
        if (face == set->entries[i]->face_index && simulations == set->entries[i]->simulations &&
                is_same_fontfile(file, set->entries[i]->file))
        {
            *index = i;
            *exists = TRUE;
            break;
        }
    }
    IDWriteFontFile_Release(file);
    return S_OK;
}

static HRESULT WINAPI dwritefontset_FindFontFace(IDWriteFontSet3 *iface, IDWriteFontFace *face,
        UINT32 *index, BOOL *exists)
{
    IDWriteFontFace3 *face3;
    IDWriteFontFaceReference *reference;
    HRESULT hr;

    if (!face) return E_INVALIDARG;
    if (FAILED(hr = IDWriteFontFace_QueryInterface(face, &IID_IDWriteFontFace3, (void **)&face3))) return hr;
    hr = IDWriteFontFace3_GetFontFaceReference(face3, &reference);
    IDWriteFontFace3_Release(face3);
    if (FAILED(hr)) return hr;
    hr = dwritefontset_FindFontFaceReference(iface, reference, index, exists);
    IDWriteFontFaceReference_Release(reference);
    return hr;
}


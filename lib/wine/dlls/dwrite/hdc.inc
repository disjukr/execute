/* Execute retains the selected SFNT in the DC, including after removal of
 * its registration. Let Wine own a copy, independent of subsequent selects. */
static HRESULT WINAPI gdiinterop_CreateFontFaceFromHdc(IDWriteGdiInterop1 *iface,
        HDC hdc, IDWriteFontFace **face)
{
    struct gdiinterop *interop = impl_from_IDWriteGdiInterop1(iface);
    IDWriteFontFile *file;
    DWRITE_FONT_FILE_TYPE filetype;
    DWRITE_FONT_FACE_TYPE facetype;
    UINT32 count;
    BOOL supported;
    HRESULT hr;
    void *data;
    DWORD size;

    if (!face) return E_INVALIDARG;
    *face = NULL;
    if (!hdc) return E_INVALIDARG;
    size = GetFontData(hdc, 0, 0, NULL, 0);
    if (!size || size == GDI_ERROR) return E_FAIL;
    if (!(data = malloc(size))) return E_OUTOFMEMORY;
    if (GetFontData(hdc, 0, 0, data, size) != size)
    {
        free(data);
        return E_FAIL;
    }
    hr = IDWriteInMemoryFontFileLoader_CreateInMemoryFontFileReference(interop->memory,
            (IDWriteFactory *)interop->factory, data, size, NULL, &file);
    free(data);
    if (FAILED(hr)) return hr;
    hr = IDWriteFontFile_Analyze(file, &supported, &filetype, &facetype, &count);
    if (SUCCEEDED(hr))
        hr = supported ? IDWriteFactory7_CreateFontFace(interop->factory, facetype, 1, &file,
                0, DWRITE_FONT_SIMULATIONS_NONE, face) : DWRITE_E_FILEFORMAT;
    IDWriteFontFile_Release(file);
    return hr;
}
